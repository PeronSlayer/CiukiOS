/* P2 cooperative token, task ownership and transactional creation.
 * SPDX-License-Identifier: MIT */
#include "host.h"
static unsigned task_index(struct w16_host *h, uint32_t tid) {
    for (unsigned i=0;i<W16_TASKS_MAX;i++)
        if ((h->tasks[i].flags&W16_TASK_LIVE) && h->state[i].tid==tid) return i;
    return W16_TASKS_MAX;
}
static void select_task(struct w16_host *h,unsigned i) {
    h->binding.current=&h->tasks[i]; h->binding.local=&h->state[i].local;
    h->ui.owner=h->tasks[i].handle;
}
int w16_host_enter(struct w16_host *h,unsigned i) {
    if (i>=W16_TASKS_MAX || !(h->tasks[i].flags&W16_TASK_LIVE)) return 0;
    uint32_t tid=h->ops.tid(h->cookie);
    if (!tid || tid!=h->state[i].tid) return 0;
    if (__atomic_load_n(&h->token,__ATOMIC_ACQUIRE)==tid) {h->recursion++;select_task(h,i);return 1;}
    for (;;) {
        if (__atomic_load_n(&h->dying,__ATOMIC_ACQUIRE)) return 0;
        uint32_t epoch=__atomic_load_n(&h->epoch,__ATOMIC_ACQUIRE),zero=0;
        uint32_t locked=__atomic_load_n(&h->locked,__ATOMIC_ACQUIRE);
        uint32_t directed=__atomic_load_n(&h->directed,__ATOMIC_ACQUIRE);
        if ((!locked || locked==h->tasks[i].handle) && (!directed || directed==h->tasks[i].handle) &&
            __atomic_compare_exchange_n(&h->token,&zero,tid,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED)) {
            h->recursion=1;h->state[i].waiting=0;
            __atomic_store_n(&h->directed,0,__ATOMIC_RELEASE);
            /* fx-win16beta round 2: another task held the processor before: the switch goes to the TOOLHELP
             * NF_TASKSWITCH callbacks (NFY_TASKOUT, NFY_TASKIN) at this task's next run (run.c drive). */
            if(h->last_task!=h->tasks[i].handle){h->switch_from=h->last_task;h->last_task=h->tasks[i].handle;h->switch_pending=1;}
            select_task(h,i);return 1;
        }
        h->state[i].waiting=1;
        h->ops.wait(h->cookie,&h->epoch,epoch);
    }
}
void w16_host_leave(struct w16_host *h) {
    if (__atomic_load_n(&h->token,__ATOMIC_ACQUIRE)!=h->ops.tid(h->cookie) || !h->recursion) return;
    if (--h->recursion) return;
    __atomic_store_n(&h->token,0,__ATOMIC_RELEASE);
    __atomic_add_fetch(&h->epoch,1,__ATOMIC_RELEASE);h->ops.wake(h->cookie,&h->epoch);
}
void w16_host_before_wait(struct w16_host *h,uint32_t *depth) {
    *depth=0;
    if (__atomic_load_n(&h->token,__ATOMIC_ACQUIRE)!=h->ops.tid(h->cookie)) return;
    *depth=h->recursion;h->recursion=1;w16_host_leave(h);
}
void w16_host_after_wait(struct w16_host *h,uint32_t depth) {
    if (!depth) return;
    unsigned i=task_index(h,h->ops.tid(h->cookie));
    if (i<W16_TASKS_MAX && w16_host_enter(h,i)) {h->recursion=depth;(void)w16_host_poll(h);}
}
/* Only the thread currently running a native body for a live Win16 task
 * may reacquire its context. Never inspect binding.current without token
 * ownership: another task may have selected itself while we were native. */
int w16_host_native_enter(struct w16_host *h) {
    uint32_t tid=h->ops.tid(h->cookie);
    if(!tid || h->dying)return -1;
    if(__atomic_load_n(&h->token,__ATOMIC_ACQUIRE)==tid)return 0;
    unsigned i=task_index(h,tid);
    if(i==W16_TASKS_MAX || !h->state[i].native_depth)return -1;
    return w16_host_enter(h,i)?1:-1;
}
void w16_host_native_leave(struct w16_host *h,int acquired) {
    if(acquired>0)w16_host_leave(h);
}
static int callback_enter(void *p){return w16_host_native_enter(p);}
static void callback_leave(void *p,int acquired){w16_host_native_leave(p,acquired);}
int w16_host_poll(struct w16_host *h) {
    if(h->dying || h->token!=h->ops.tid(h->cookie))return 0;
    unsigned task=task_index(h,h->ops.tid(h->cookie));if(task==W16_TASKS_MAX)return 0;
    uint32_t bit=1u<<task;if(h->polling&bit)return 1;
    /* Consume the previous nudge before clearing admission, then snapshot
     * notifications. A producer after the clear posts a fresh wake. */
    if(h->ops.ack_nudge)h->ops.ack_nudge(h->cookie);
    __atomic_store_n(&h->state[task].nudged,0,__ATOMIC_RELEASE);
    h->polling|=bit;int ok=w16ui_multimedia_poll(&h->ui);h->polling&=~bit;return ok;
}
void w16_host_yield(struct w16_host *h,uint16_t target) {
    unsigned i=task_index(h,h->ops.tid(h->cookie));
    if (i==W16_TASKS_MAX || h->locked) return;
    for (unsigned j=0;j<W16_TASKS_MAX;j++)
        if ((h->tasks[j].flags&W16_TASK_LIVE) && !h->state[j].exiting && h->tasks[j].handle==target && h->state[j].waiting)
            __atomic_store_n(&h->directed,target,__ATOMIC_RELEASE);
    uint32_t depth;w16_host_before_wait(h,&depth);
    h->ops.pause(h->cookie);w16_host_after_wait(h,depth);
}
static uintptr_t resolve(void *p,const char *m,const char *n) {
    struct w16_host *h=((struct w16ui_binding *)p)->invoke_cookie;
    return h->ops.resolve(h->cookie,m,n);
}
static void yield(void *p) {struct w16_host *h=((struct w16ui_binding *)p)->invoke_cookie;w16_host_yield(h,0);}
static int poll_events(void *p) {return w16_host_poll(((struct w16ui_binding *)p)->invoke_cookie);}
static int escaping(void *p) {
    struct w16ui_binding *b=p;struct w16_host *h=b->invoke_cookie;
    if(!b->current)return 0;
    /* fx-win16beta round 2: a task another task terminated (TOOLHELP TerminateApp) unwinds its native waits and modal
     * loops as an escaping one does; the host ends it when the bridge returns (run.c). */
    unsigned i=(unsigned)(b->current-h->tasks);return i<W16_TASKS_MAX && (h->state[i].escaped || h->state[i].terminate);
}
/* win16fix: the bridge's declined nested callback level (callback.c) reaches the host's log. */
static void ui_diagnostic(void *p,const char *reason,uint32_t error) {
    struct w16_host *h=((struct w16ui_binding *)p)->invoke_cookie;
    static const char depth[]="win16-callback-depth";unsigned k=0;
    if(!h || !h->ops.diagnostic || !reason)return;
    while(depth[k] && reason[k]==depth[k])k++;
    if(!depth[k] && !reason[k])h->ops.diagnostic(h->cookie,reason,error);
}
static int wake(void *p,uint16_t task) {
    struct w16_host *h=((struct w16ui_binding *)p)->invoke_cookie;
    for(unsigned i=0;i<W16_TASKS_MAX;i++)if(h->tasks[i].handle==task && (h->tasks[i].flags&W16_TASK_LIVE)) {
        __atomic_add_fetch(&h->state[i].events,1,__ATOMIC_RELEASE);
        h->ops.wake(h->cookie,&h->state[i].events);
        if(h->ops.nudge && !__atomic_exchange_n(&h->state[i].nudged,1,__ATOMIC_ACQ_REL))h->ops.nudge(h->cookie,h->state[i].tid);
        return 1;
    }
    return 0;
}
static int queue_count(void *p,uint16_t task,uint32_t *count) {
    struct w16_host *h=p;
    for(unsigned i=0;i<W16_TASKS_MAX;i++)if(h->tasks[i].handle==task)
        return h->ops.queue_count && h->ops.queue_count(h->cookie,h->state[i].tid,count);
    return 0;
}
/* fx-win16beta: the bridge's INT 21h for a task, on the same DOS session as its _lopen and DOS3Call (files.c). */
static int ui_dos(void *p,struct w16_task *task,struct w16ui_dos_regs *r) {
    struct w16_host *h=p;
    if(!h->ops.dos || task<h->tasks || task>=h->tasks+W16_TASKS_MAX)return 0;
    struct ciuki_w32_win16_args f={.eax=r->ax,.ebx=r->bx,.ecx=r->cx,.edx=r->dx,.esi=r->si,.edi=r->di,.ds=r->ds,.es=r->es,.eflags=r->flags};
    uint32_t error=h->ops.dos(h->cookie,task,&f);
    if(error)return 0;
    r->ax=(uint16_t)f.eax;r->bx=(uint16_t)f.ebx;r->cx=(uint16_t)f.ecx;r->dx=(uint16_t)f.edx;
    r->si=(uint16_t)f.esi;r->di=(uint16_t)f.edi;r->ds=f.ds;r->es=f.es;r->flags=(uint16_t)f.eflags;return 1;
}
static uint32_t ui_environment(void *p,struct w16_task *task) {
    struct w16_host *h=p;
    if(task<h->tasks || task>=h->tasks+W16_TASKS_MAX)return 0;
    return (uint32_t)h->state[task-h->tasks].env_block<<16;
}
extern const struct w16_export w16_host_kernel_exports[];
extern const uint32_t w16_host_kernel_count;
/* fx-inst-win16: DDEML and WIN87EM are builtins too (Windows 3.1/9x SYSTEM
 * modules; Wine 10.0 ddeml.dll16, win87em.dll16). fx-pointprint c32: DIBENG,
 * CiukiOS's DIB engine (dibeng.c), unless the user installed their own. */
/* fx-win16beta: OLECLI and OLESVR (ole1.c), the OLE 1.0 libraries of Windows 3.1 and 9x's SYSTEM directory: Write,
 * Cardfile, Paintbrush, Sound Recorder and Packager import them and do not load without them. */
static const char *const modules[]={"KERNEL","USER","GDI","SHELL","COMMDLG","MMSYSTEM","VER","TOOLHELP","WINMEM32","LZEXPAND","SOUND","KEYBOARD","DDEML","WIN87EM","DIBENG","OLECLI","OLESVR"};
_Static_assert(sizeof(modules)/sizeof(modules[0])<=sizeof(((struct w16_host *)0)->builtins)/sizeof(struct w16_builtin),
               "every builtin module has a slot");
static int equal(const char *a,const char *b){while(*a && *a==*b){a++;b++;}return !*a && !*b;}
/* fx-win16beta: ops.builtin_proc, the stub KERNEL.GetProcAddress gives for a builtin's export (run.c case 50). */
static int ui_builtin_proc(void *p,const char *module,uint16_t ordinal,uint32_t *far) {
    struct w16_host *h=p;*far=0;
    for(unsigned b=0;b<h->builtin_count;b++)if(equal(module,h->builtins[b].name)) {
        const struct w16_export *entry=w16_exports_find(h->builtins[b].exports,h->builtins[b].count,ordinal,"",0);
        return entry && !w16_stubs_bind(&h->stubs,(uint16_t)b,entry,far);
    }
    return 0;
}
/* fx-win16beta: ops.driver_load/driver_free, USER.OpenDriver/CloseDriver's module (run.c w16_host_driver_load). */
static uint32_t ui_driver_load(void *p,const char *file,uint16_t *module,uint32_t *proc){return w16_host_driver_load(p,file,module,proc);}
static uint32_t ui_driver_free(void *p,uint16_t module){return w16_host_driver_free(p,module);}
static uint32_t bios(struct w16_host *h) {
    uint32_t error=w16_global_alloc_ex(&h->globals,0,0x500,0,W16_GBLOCK_READONLY,&h->bios_ivt);
    if(error)return error;
    uint32_t size;uint8_t *data=w16_global_pointer(&h->globals,h->bios_ivt,&size);
    w16_put16(data+0x410,0x20);w16_put16(data+0x413,640);data[0x449]=3;w16_put16(data+0x44a,80);
    struct w16_global_block *block=w16_global_block_of(&h->globals,h->bios_ivt);
    error=w16_sel_alloc(&h->selectors,block->base+0x400,0x100,false,false,0,&h->bios_bda);
    if(error)return error;
    error=w16_global_alloc_ex(&h->globals,0,65536,0,W16_GBLOCK_READONLY,&h->bios_rom);if(error)return error;
    data=w16_global_pointer(&h->globals,h->bios_rom,&size);w16_copy(data+0xfff5,"06/01/98",8);data[0xfffe]=0xfc;
    return w16_global_alloc_ex(&h->globals,0,65536,0,W16_GBLOCK_READONLY,&h->bios_zero);
}
static uint32_t builtins(struct w16_host *h) {
    uint32_t count;const struct w16ui_export *ui=w16ui_exports(&count);
    for(unsigned m=0;m<sizeof(modules)/sizeof(modules[0]);m++) {
        struct w16_builtin *b=&h->builtins[h->builtin_count++];
        b->name=modules[m];b->exports=h->exports+h->export_count;
        if(!m)for(unsigned i=0;i<w16_kernel_equate_count;i++) {
            struct w16_export entry=w16_kernel_equates[i];
            switch(entry.ordinal) {
            case 173:case 194:entry.constant=h->bios_rom;break;
            case 183:entry.constant=h->bios_ivt;break;
            case 193:entry.constant=h->bios_bda;break;
            case 174:case 179:case 181:case 182:case 190:case 195:entry.constant=h->bios_zero;break;
            }
            h->exports[h->export_count++]=entry;
        }
        for(unsigned i=0;i<w16_host_kernel_count;i++)if(equal(modules[m],w16_host_kernel_exports[i].module))
            h->exports[h->export_count++]=w16_host_kernel_exports[i];
        for(unsigned i=0;i<count;i++)if(equal(ui[i].module,modules[m])) {
            int exists=0;
            for(unsigned j=(unsigned)(b->exports-h->exports);j<h->export_count;j++)
                if(h->exports[j].ordinal==ui[i].ordinal)exists=1;
            if(exists)continue;
            if(h->export_count==W16_HOST_EXPORTS)return W16_ERROR_NOT_ENOUGH_MEMORY;
            if(!w16ui_runtime_export(ui[i].module,ui[i].ordinal,0,&h->exports[h->export_count]))return 87;
            h->export_count++;
        }
        b->count=(uint32_t)(h->exports+h->export_count-b->exports);
        uint32_t bad;
        if(w16_exports_check(b->exports,b->count,&bad))return 87;
    }
    return 0;
}
uint32_t w16_host_init(struct w16_host *h,const struct w16_host_ops *ops,void *cookie,
    const struct w16_memory_ops *memory,void *memory_cookie,const struct w16_ldt_ops *ldt,void *ldt_cookie,
    const struct w16_run_ops *run,void *run_cookie,w16_open_fn open,void *open_cookie) {
    if(!h || !ops || !ops->tid || !ops->wait || !ops->wake || !ops->pause || !ops->resolve ||
       !ops->probe || !memory || !ldt || !run || !run->run)return 87;
    w16_zero(h,sizeof(*h));h->ops=*ops;h->cookie=cookie;h->memory=memory;h->memory_cookie=memory_cookie;
    h->run=run;h->run_cookie=run_cookie;
    h->winmem.selectors=&h->selectors;h->winmem.resolve=ops->resolve;h->winmem.cookie=cookie;
    h->clock=h->ops.resolve(h->cookie,"kernel32.dll","GetTickCount");
    uint32_t e=w16_sel_init(&h->selectors,ldt,ldt_cookie,W16_LDT_CAPACITY,CIUKI_W32_LOW,CIUKI_W32_APP_LIMIT);
    if(e)return e;
    if((e=w16_global_init(&h->globals,&h->selectors,memory,memory_cookie)))return e;
    if((e=w16_stubs_init(&h->stubs,&h->globals)))return e;
    if((e=bios(h)))goto failed;
    if((e=w16_global_alloc_code(&h->globals,0,1024,0,&h->interrupt_stubs)))goto failed;
    uint32_t stub_bytes;uint8_t *stub=w16_global_pointer(&h->globals,h->interrupt_stubs,&stub_bytes);
    for(unsigned n=0;n<256;n++){stub[n*4]=0xcd;stub[n*4+1]=0xf1;stub[n*4+2]=0xcf;stub[n*4+3]=0xcc;}
    if((e=builtins(h)))goto failed;
    if((e=w16_ldr_init(&h->loader,&h->globals,&h->stubs,h->builtins,h->builtin_count,open,open_cookie)))goto failed;
    h->loader.retire=w16_host_retire_module;h->loader.retire_cookie=h;
    h->loader.dynalink=W16_LDR_UNDEFINED_DYNALINK; /* Windows 3.x/9x import binding (fx-bc-w16c) */
    /* fx-inst-win16: self-loading modules run their own loader (Wine 10.0
     * ne_segment.c NE_LoadAllSegments), as Windows 3.x/9x KERNEL does.
     * fx-win16beta: NE segment flag 2000h is a 32-bit (USE32) segment for
     * every module, as Windows 98's KRNL386 loads it: Windows 98 SE's own
     * GDI.EXE (segments 32, 36, 37, 39, flags 3D10h/3C10h/3D50h) and
     * DIBENG.DLL (nine segments) carry it on code that decodes only as
     * 32-bit instructions, and Wine 10.0 dlls/krnl386.exe16/ne_segment.c
     * NE_CreateSegment gives such a segment LDT_FLAGS_32BIT. No launch
     * opt-in: the bit selects the descriptor's D/B width, nothing else. */
    h->load_policy|=W16_LDR_ALLOW_SELFLOAD|W16_LDR_ALLOW_OSFIXUP|W16_LDR_ALLOW_USE32;
    struct w16ui_ops uiops={.resolve=resolve,.yield=yield,.wake16=wake,.escaping=escaping,.poll=poll_events,.diagnostic=ui_diagnostic};
    w16ui_init(&h->ui,&uiops,&h->binding,0);
    h->ui.group_handles=1; /* Windows 9x USER/GDI identities span cooperative tasks. */
    h->binding=(struct w16ui_binding){.selectors=&h->selectors,.globals=&h->globals,.loader=&h->loader,
        .stubs=&h->stubs,.tasks=h->tasks,.task_count=W16_TASKS_MAX,.probe=ops->probe,.probe_cookie=cookie,
        .invoke=w16_host_callback,.invoke_cookie=h,.queue_count=queue_count,.queue_cookie=h,
        .native_enter=callback_enter,.native_leave=callback_leave,.dos=ui_dos,.environment=ui_environment,.dos_cookie=h,
        .builtin_proc=ui_builtin_proc,.driver_load=ui_driver_load,.driver_free=ui_driver_free};
    if(!w16ui_runtime_bind(&h->binding,&h->ui)){e=87;goto failed;}
    return 0;
failed:w16_host_destroy(h,1);return e;
}
/* The program entry of task i (P4): its instance, if none yet, and the
 * entry registers, DGROUP and initial stack. */
uint32_t w16_host_task_entry(struct w16_host *h,unsigned i) {
    struct w16_host_state *s=&h->state[i];struct w16_task *t=&h->tasks[i];uint32_t e;
    if(!t->instance && (e=w16_ldr_new_instance(&h->loader,s->slot,&t->instance)))return e;
    if((e=w16_entry_regs(&h->loader,s->slot,W16_ENTRY_PROGRAM,t->instance,0,t->psp,&t->regs)))return e;
    t->dgroup=t->regs.ds;t->stack_ss=t->regs.ss;t->stack_sp=(uint16_t)t->regs.esp;return 0;
}
/* Windows 98 compatibility flags of a module, read from WIN.INI [Compatibility] when its
 * task is made (Windows 98 Resource Kit, ch. 25, "Fixing Version-Checking Errors": the
 * entry <compiled module name>=0x00200000 makes KERNEL.GetVersion answer 3.10; the module
 * name is the NE module name, what QuickView shows). The profile service is the native
 * KERNEL32 GetProfileStringA (the same WIN.INI the guest edits); the key match is the
 * profile service's own (case-insensitive). The value is hexadecimal with 0x or decimal. */
uint32_t w16_host_compat_flags(struct w16_host *h,const char *module) {
    typedef uint32_t (W32API *profile_fn)(const char *,const char *,const char *,char *,uint32_t);
    char text[24];uint32_t value=0;
    uintptr_t profile=module && module[0]?h->ops.resolve(h->cookie,"kernel32.dll","GetProfileStringA"):0;
    if(!profile || !((profile_fn)profile)("Compatibility",module,"",text,sizeof text))return 0;
    unsigned i=0;while(text[i]==' ' || text[i]=='\t')i++;
    unsigned base=10;if(text[i]=='0' && (text[i+1]=='x' || text[i+1]=='X')){base=16;i+=2;}
    for(;text[i];i++) {
        unsigned digit=text[i]>='0' && text[i]<='9'?(unsigned)(text[i]-'0'):text[i]>='a' && text[i]<='f'?(unsigned)(text[i]-'a'+10):
                       text[i]>='A' && text[i]<='F'?(unsigned)(text[i]-'A'+10):16u;
        if(digit>=base)break;
        value=value*base+digit;
    }
    return value;
}
uint32_t w16_host_task(struct w16_host *h,const uint8_t *bytes,uint32_t size,const char *path,
                       const char *tail,const char *environment,uint16_t show,unsigned *index) {
    unsigned i;for(i=0;i<W16_TASKS_MAX;i++)if(!(h->tasks[i].flags&W16_TASK_LIVE))break;
    if(i==W16_TASKS_MAX)return 8;
    if(h->ops.reap)h->ops.reap(h->cookie,i);
    struct w16_host_state *s=&h->state[i];struct w16_task *t=&h->tasks[i];
    w16_zero(s,sizeof(*s));w16_zero(t,sizeof(*t));
    struct w16_load_error error;uint32_t e=w16_ldr_load(&h->loader,bytes,size,path,h->load_policy,&s->slot,&error);
    if(e)return e;
    struct w16_module *m=&h->loader.modules[s->slot];
    if(m->library){e=11;goto failed;}
    /* fx-inst-win16: a self-loading program gets its instance and entry
     * registers after its self-loader ran (w16_host_execute). */
    int selfload=m->state==W16_MOD_SELFLOAD;
    if(!selfload && (e=w16_ldr_new_instance(&h->loader,s->slot,&t->instance)))goto failed;
    if((e=w16_global_alloc(&h->globals,0,512,0,&s->tdb)))goto failed;
    t->handle=W16_GLOBAL_SELECTOR_OF(s->tdb);t->module=m->handle;t->show=show;
    t->compat=w16_host_compat_flags(h,m->name);
    uint32_t dos;
    if((e=w16_global_dos_alloc(&h->globals,512,t->handle,&dos)))goto failed;
    s->psp_block=(uint16_t)dos;t->psp=(uint16_t)dos;
    uint32_t env_bytes=0;
    if(environment)while(environment[env_bytes] && env_bytes<32760) {
        while(environment[env_bytes] && env_bytes<32760)env_bytes++;
        env_bytes++;
    }
    if(env_bytes>=32760){e=87;goto failed;}
    /* fx-is5win16: after the strings, the DOS 3+ program-name tail (word 1
     * and the module's path), as Windows and Wine's GetDOSEnvironment16
     * (krnl386.exe16/task.c) give it to a task. */
    unsigned path_bytes=0;while(path && path[path_bytes] && path_bytes<W16_MODULE_PATH-1)path_bytes++;
    unsigned tail_at=env_bytes?env_bytes+1:2;
    if((e=w16_global_dos_alloc(&h->globals,tail_at+2+path_bytes+1,t->handle,&dos)))goto failed;
    s->env_block=(uint16_t)dos;
    uint32_t n;uint8_t *env=w16_global_pointer(&h->globals,s->env_block,&n);
    if(env_bytes)w16_copy(env,environment,env_bytes);env[env_bytes]=env[env_bytes+1]=0;
    w16_put16(env+tail_at,1);if(path_bytes)w16_copy(env+tail_at+2,path,path_bytes);env[tail_at+2+path_bytes]=0;
    uint8_t *psp=w16_global_pointer(&h->globals,s->psp_block,&n);
    psp[0]=0xcd;psp[1]=0x20;w16_put16(psp+0x2c,(uint16_t)dos);
    for(unsigned j=0;j<20;j++)psp[0x18+j]=(uint8_t)(j<5?j:255);
    w16_put16(psp+0x32,20);w16_put16(psp+0x34,0x18);w16_put16(psp+0x36,t->psp);
    unsigned len=0;if(tail)while(tail[len] && len<126){psp[0x81+len]=(uint8_t)tail[len];len++;}
    psp[0x80]=(uint8_t)len;psp[0x81+len]=13;
    if(!selfload && (e=w16_host_task_entry(h,i)))goto failed;
    t->dos.psp=t->psp;t->dos.environment=s->env_block;
    t->dos.dta_seg=t->psp;t->dos.dta_off=0x80;t->dos.drive=2;t->dos.handles=20;t->virtual_if=1;
    for(unsigned j=0;j<20;j++)t->dos.jft[j]=(uint16_t)(j<5?j:0xffffu);
    if((e=w16_thunks_init(&s->thunks,&h->globals,t->handle)))goto failed;
    t->thunk_segment=s->thunks.selector;t->flags=W16_TASK_LIVE;s->events=1;
    if(h->ops.worker) {e=h->ops.worker(h->cookie,h,i,&s->tid);if(e)goto failed;}
    else s->tid=h->ops.tid(h->cookie);
    t->thread=(uint16_t)s->tid;h->binding.native_threads[i]=s->tid;
    __atomic_store_n(&s->start,1,__ATOMIC_RELEASE);
    h->ops.wake(h->cookie,&s->start);*index=i;return 0;
failed:
    w16_thunks_destroy(&s->thunks);
    if(s->env_block)w16_global_dos_free(&h->globals,s->env_block);
    if(s->psp_block)w16_global_dos_free(&h->globals,s->psp_block);
    if(s->tdb)w16_global_free(&h->globals,s->tdb);
    if(t->instance)w16_ldr_free_instance(&h->loader,s->slot,t->instance);
    w16_ldr_release(&h->loader,s->slot);w16_zero(t,sizeof(*t));w16_zero(s,sizeof(*s));return e;
}
/* fx-pointprint c28: a task without a program module for the printer-driver host (host.h). Its TDB, PSP and environment
 * are made as w16_host_task makes them (DOS file calls of a driver need the PSP); its stack is a fixed data segment, also
 * its DS. It runs on the calling thread (no worker), is selected and holds the Win16 token from here until
 * w16_host_service_end. s->slot names no module until the caller loads one (w16_host_load_library). */
uint32_t w16_host_service_task(struct w16_host *h,uint32_t stack_bytes,unsigned *index) {
    if(!h || !index || h->dying || stack_bytes<1024u || stack_bytes>65536u)return 87;
    unsigned i;for(i=0;i<W16_TASKS_MAX;i++)if(!(h->tasks[i].flags&W16_TASK_LIVE))break;
    if(i==W16_TASKS_MAX)return 8;
    if(h->ops.reap)h->ops.reap(h->cookie,i);
    struct w16_host_state *s=&h->state[i];struct w16_task *t=&h->tasks[i];
    w16_zero(s,sizeof(*s));w16_zero(t,sizeof(*t));s->slot=W16_MODULES_MAX;
    uint32_t e,dos,n;uint16_t stack=0;
    if((e=w16_global_alloc(&h->globals,0,512,0,&s->tdb)))goto failed;
    t->handle=W16_GLOBAL_SELECTOR_OF(s->tdb);
    if((e=w16_global_dos_alloc(&h->globals,512,t->handle,&dos)))goto failed;
    s->psp_block=(uint16_t)dos;t->psp=(uint16_t)dos;
    if((e=w16_global_dos_alloc(&h->globals,16,t->handle,&dos)))goto failed;
    s->env_block=(uint16_t)dos;
    uint8_t *env=w16_global_pointer(&h->globals,s->env_block,&n);w16_zero(env,n);
    uint8_t *psp=w16_global_pointer(&h->globals,s->psp_block,&n);
    psp[0]=0xcd;psp[1]=0x20;w16_put16(psp+0x2c,(uint16_t)dos);
    for(unsigned j=0;j<20;j++)psp[0x18+j]=(uint8_t)(j<5?j:255);
    w16_put16(psp+0x32,20);w16_put16(psp+0x34,0x18);w16_put16(psp+0x36,t->psp);psp[0x80]=0;psp[0x81]=13;
    if((e=w16_global_alloc(&h->globals,0,stack_bytes,t->handle,&stack)))goto failed;
    uint16_t ss=W16_GLOBAL_SELECTOR_OF(stack);
    t->dgroup=ss;t->stack_ss=ss;t->stack_sp=(uint16_t)((stack_bytes-2u)&0xfffeu);
    s->frame.ss=ss;s->frame.ds=ss;s->frame.esp=t->stack_sp;s->frame.eflags=0x202;
    t->regs.ss=ss;t->regs.ds=ss;t->regs.esp=t->stack_sp;
    t->dos.psp=t->psp;t->dos.environment=s->env_block;
    t->dos.dta_seg=t->psp;t->dos.dta_off=0x80;t->dos.drive=2;t->dos.handles=20;t->virtual_if=1;
    for(unsigned j=0;j<20;j++)t->dos.jft[j]=(uint16_t)(j<5?j:0xffffu);
    if((e=w16_thunks_init(&s->thunks,&h->globals,t->handle)))goto failed;
    t->thunk_segment=s->thunks.selector;t->flags=W16_TASK_LIVE;s->events=1;s->running=1;
    s->tid=h->ops.tid(h->cookie);t->thread=(uint16_t)s->tid;h->binding.native_threads[i]=s->tid;
    if(!w16_host_enter(h,i)){e=5;t->flags=0;goto failed;}
    *index=i;return 0;
failed:
    w16_thunks_destroy(&s->thunks);
    if(stack)w16_global_free(&h->globals,stack);
    if(s->env_block)w16_global_dos_free(&h->globals,s->env_block);
    if(s->psp_block)w16_global_dos_free(&h->globals,s->psp_block);
    if(s->tdb)w16_global_free(&h->globals,s->tdb);
    h->binding.native_threads[i]=0;h->binding.discard_notify[i]=0;w16_zero(t,sizeof(*t));w16_zero(s,sizeof(*s));return e;
}
/* The driver modules the task still uses are released (their WEP runs) before its blocks go. */
void w16_host_service_end(struct w16_host *h,unsigned i) {
    if(!h || i>=W16_TASKS_MAX || !(h->tasks[i].flags&W16_TASK_LIVE))return;
    struct w16_host_state *s=&h->state[i];struct w16_task *t=&h->tasks[i];
    if(!h->dying)for(unsigned m=0;m<W16_MODULES_MAX;m++)while(s->library_uses[m]) {
        s->library_uses[m]--;if(w16_host_release_module(h,i,m))break;
    }
    uint16_t stack=t->stack_ss?(uint16_t)w16_global_handle(&h->globals,t->stack_ss):0,owner=t->handle;
    w16_host_toolhelp_forget(h,owner);
    w16_thunks_destroy(&s->thunks);
    if(stack)w16_global_free(&h->globals,stack);
    if(s->env_block)w16_global_dos_free(&h->globals,s->env_block);
    if(s->psp_block)w16_global_dos_free(&h->globals,s->psp_block);
    w16_global_free_owner(&h->globals,owner);   /* what the driver allocated for this task */
    if(s->tdb)w16_global_free(&h->globals,s->tdb);
    if(h->binding.current==t)h->binding.current=0;
    h->binding.native_threads[i]=0;h->binding.discard_notify[i]=0;w16_zero(t,sizeof(*t));w16_zero(s,sizeof(*s));
    w16_host_leave(h);
}
int w16_host_destroy(struct w16_host *h,int forced) {
    if(!h)return 1;
    (void)forced;
    __atomic_store_n(&h->dying,1,__ATOMIC_RELEASE);h->epoch++;
    if(h->ops.wake)h->ops.wake(h->cookie,&h->epoch);
    if(h->binding.ui)w16ui_runtime_unbind(&h->binding);
    /* Stop producers before releasing their stable cookies. A failed drain
     * leaves the host intact: the native caller must terminate the process
     * and let the kernel retire its threads before reclaiming these pages. */
    if(!w16ui_modeless_stop(&h->ui) || !w16ui_mmio_stop(&h->ui) ||
       !w16ui_multimedia_stop(&h->ui))return 0;
    unsigned attempt=0;
    while(!w16ui_multimedia_release(&h->ui)) {
        if(++attempt==1024 || !h->ops.pause)return 0;
        h->ops.pause(h->cookie);
    }
    w16_host_lz_destroy(h);
    if(h->binding.ui && !w16ui_runtime_dispose_callbacks(&h->binding))return 0;
    w16_winmem_destroy(&h->winmem);
    for(unsigned i=0;i<W16_TASKS_MAX;i++) {
        struct w16_host_state *s=&h->state[i];
        if(h->ops.dos && (h->tasks[i].flags&W16_TASK_LIVE))h->ops.dos(h->cookie,&h->tasks[i],0);
        w16_thunks_destroy(&s->thunks);
        if(s->env_block)w16_global_dos_free(&h->globals,s->env_block);
        if(s->psp_block)w16_global_dos_free(&h->globals,s->psp_block);
        if(s->tdb)w16_global_free(&h->globals,s->tdb);
        h->tasks[i].flags=0;
    }
    w16_ldr_destroy(&h->loader);w16_stubs_destroy(&h->stubs);
    if(h->bios_bda){w16_sel_free(&h->selectors,h->bios_bda);h->bios_bda=0;}
    for(unsigned i=0;i<W16_GLOBAL_BLOCKS_MAX;i++)if(h->linear[i].bytes) {
        h->memory->release(h->memory_cookie,h->linear[i].base,h->linear[i].bytes);h->linear[i].bytes=0;
    }
    for(unsigned i=0;i<W16_MODULES_MAX;i++)if(h->library_local[i]) {
        h->memory->meta_free(h->memory_cookie,h->library_local[i]);h->library_local[i]=0;
    }
    for(unsigned i=0;i<16;i++)if(h->block_local[i].heap) {
        h->memory->meta_free(h->memory_cookie,h->block_local[i].heap);h->block_local[i].heap=0;
    }
    for(unsigned i=0;i<W16_GLOBAL_BLOCKS_MAX;i++)if(h->globals.blocks[i].kind&W16_GBLOCK_LIVE)
        w16_global_free(&h->globals,h->globals.blocks[i].handle);
    for(unsigned i=0;i<h->selectors.capacity;i++) {
        unsigned kind=h->selectors.entries[i].kind;
        if(kind==W16_SEL_FREE || kind==W16_SEL_RESERVED_ENTRY)continue;
        if(i<W16_LDT_RESERVED)w16_sel_specific(&h->selectors,W16_SEL_OF(i),false);
        else w16_sel_free(&h->selectors,W16_SEL_OF(i));
    }
    return h->selectors.used==W16_LDT_RESERVED;
}
