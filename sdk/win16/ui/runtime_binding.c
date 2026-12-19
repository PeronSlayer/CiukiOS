/* No frozen ABI records are changed by this binding. SPDX-License-Identifier: MIT */
#include "runtime_binding.h"
static int access(struct w16ui_binding *b,uint32_t p,uint32_t n,void **out,int write,int huge) {
    uint16_t sel=p>>16;uint32_t off=p&65535;
    const struct w16_selector *e=w16_sel_entry(b->selectors,sel);
    if(!e || !(e->flags&W16_SELF_PRESENT) || (write && !(e->flags&W16_SELF_WRITABLE)) ||
       off>e->bytes || n>e->bytes-off || (!huge && n>65536u-off) ||
       e->base>UINT32_MAX-off || !b->probe)return 0;
    if(huge && n>65536u-off) {
        /* Validate every tile against the same run; a numerically adjacent
         * unrelated selector must never extend a caller's buffer. */
        uint32_t head=W16_SEL_INDEX(sel);
        while(head>=W16_LDT_RESERVED && !(b->selectors->entries[head].flags&W16_SELF_HUGE_HEAD)) {
            if(!(b->selectors->entries[head].flags&W16_SELF_HUGE_TILE))return 0;
            head--;
        }
        if(head<W16_LDT_RESERVED)return 0;
        uint32_t last=(off+n-1)/65536u,first=W16_SEL_INDEX(sel);
        const struct w16_selector *h=&b->selectors->entries[head];
        if(first<head || first-head>=h->run || last>=h->run-(first-head))return 0;
        for(uint32_t i=0;i<=last;i++) {
            const struct w16_selector *t=w16_sel_entry(b->selectors,W16_SEL_OF(first+i));
            if(!t || t->base!=e->base+i*65536u || !(t->flags&W16_SELF_PRESENT) ||
               (write && !(t->flags&W16_SELF_WRITABLE)))return 0;
        }
    }
    uint32_t linear=e->base+off;
    if(n>UINT32_MAX-linear || !b->probe(b->probe_cookie,linear,n,write))return 0;
    *out=b->globals->mem->pointer(b->globals->mem_cookie,linear,n);
    return *out!=0;
}
static int read(void *opaque,uint32_t p,void *out,uint32_t n) {
    struct w16ui_binding *b=opaque;void *q;
    if(!access(b,p,n,&q,0,0))return 0;
    w16_copy(out,q,n);return 1;
}
static int write(void *opaque,uint32_t p,const void *in,uint32_t n) {
    struct w16ui_binding *b=opaque;void *q;
    if(!access(b,p,n,&q,1,0))return 0;
    w16_copy(q,in,n);return 1;
}
static int huge_read(void *opaque,uint32_t p,void *out,uint32_t n) {
    struct w16ui_binding *b=opaque;void *q;
    if(!access(b,p,n,&q,0,1))return 0;
    w16_copy(out,q,n);return 1;
}
static int huge_write(void *opaque,uint32_t p,const void *in,uint32_t n) {
    struct w16ui_binding *b=opaque;void *q;
    if(!access(b,p,n,&q,1,1))return 0;
    w16_copy(q,in,n);return 1;
}
static void *allocate(void *opaque,uint32_t n) {
    struct w16ui_binding *b=opaque;
    return b->globals->mem->meta_alloc(b->globals->mem_cookie,n);
}
static void release(void *opaque,void *p) {
    struct w16ui_binding *b=opaque;b->globals->mem->meta_free(b->globals->mem_cookie,p);
}
static int temporary(void *opaque,uint32_t n,uint32_t *p) {
    struct w16ui_binding *b=opaque;uint16_t h;
    if(!b->current || n>65536 || w16_global_alloc(b->globals,W16_GMEM_FIXED|W16_GMEM_ZEROINIT,n,b->current->handle,&h))return 0;
    if(w16_global_lock(b->globals,h,p)){w16_global_free(b->globals,h);return 0;}
    return 1;
}
static void free_temporary(void *opaque,uint32_t p) {
    struct w16ui_binding *b=opaque;w16_global_free(b->globals,p>>16);
}
int w16ui_runtime_invoke_callback(struct w16ui_binding *b,const struct w16_callback_frame *frame,uint16_t instance,uint32_t *out) {
    if(!b->current || !(b->current->flags&W16_TASK_LIVE) || (b->current->flags&W16_TASK_EXITING) ||
       b->current->depth>=W16_CALLBACK_DEPTH || !b->invoke)return 0;
    /* P4's instance register is AX; the runtime saves/restores the complete
     * frame around invoke. Never change the guest's saved DS in this adapter. */
    struct w16_task *task=b->current;uint32_t saved=task->regs.eax;
    task->regs.eax=(saved&0xffff0000u)|instance;
    int ok=b->invoke(b->invoke_cookie,task,frame,out);
    task->regs.eax=saved;return ok;
}
static int enter16_typed(void *opaque,uint32_t proc,uint16_t instance,unsigned kind,const struct w16ui_message *m,uint32_t *out) {
    struct w16ui_binding *b=opaque;struct w16_callback_frame frame;
    unsigned runtime_kind=kind==W16UI_PROC_WINDOW?W16_CB_WNDPROC:kind==W16UI_PROC_DIALOG?W16_CB_DLGPROC:kind==W16UI_PROC_TIMER?W16_CB_TIMERPROC:0;
    return w16ui_runtime_callback(m,proc,runtime_kind,&frame) && w16ui_runtime_invoke_callback(b,&frame,instance,out);
}
static int enter16(void *opaque,uint32_t proc,uint16_t instance,const struct w16ui_message *m,uint32_t *out) {
    return enter16_typed(opaque,proc,instance,W16UI_PROC_WINDOW,m,out);
}
/* fx-inst-win16: a window class a library registers is usable by the windows other
 * modules of the group create (see special.c RegisterClass16). */
static int library_instance(void *opaque,uint16_t instance) {
    struct w16ui_binding *b=opaque;
    if(!instance || !b->loader)return 0;
    for(unsigned slot=0;slot<W16_MODULES_MAX;slot++) {
        const struct w16_module *m=&b->loader->modules[slot];
        if(m->state && m->library && (m->handle==instance || m->instance[0]==instance))return 1;
    }
    return 0;
}
static int invoke_words(void *opaque,uint32_t proc,uint16_t instance,const uint16_t *words,unsigned count,unsigned returns,uint32_t *out) {
    struct w16ui_binding *b=opaque;
    struct w16_callback_frame frame={.target=proc,.count=(uint8_t)count,.returns=(uint8_t)returns,.kind=W16_CB_CUSTOM};
    if(count>sizeof(frame.words)/sizeof(frame.words[0]))return 0;
    for(unsigned i=0;i<count;i++)frame.words[i]=words[i];
    return w16ui_runtime_invoke_callback(b,&frame,instance,out);
}
static int identity32(void *opaque,unsigned kind,uint16_t h,uintptr_t *out) {
    struct w16ui_binding *b=opaque;
    if(kind==W16UI_TASK) {
        for(unsigned i=0;i<b->task_count;i++)if((b->tasks[i].flags&W16_TASK_LIVE) && b->tasks[i].handle==h) {
            *out=b->native_threads[i]?b->native_threads[i]:b->tasks[i].thread;return 1;
        }
    } else if(b->loader)for(unsigned i=0;i<W16_MODULES_MAX;i++) {
        struct w16_module *m=&b->loader->modules[i];
        if(!m->state)continue;
        if(m->handle==h){*out=m->handle;return 1;}
        for(unsigned j=0;j<W16_TASKS_MAX;j++)if(m->instance[j] && m->instance[j]==h){*out=h;return 1;}
    }
    return 0;
}
static int identity16(void *opaque,unsigned kind,uintptr_t native,uint16_t *out) {
    struct w16ui_binding *b=opaque;
    if(kind==W16UI_TASK) {
        for(unsigned i=0;i<b->task_count;i++)if((b->tasks[i].flags&W16_TASK_LIVE) && (b->native_threads[i]?b->native_threads[i]:b->tasks[i].thread)==native) {
            *out=b->tasks[i].handle;return 1;
        }
        return 0;
    }
    uintptr_t ignored;
    if(native>65535 || !identity32(opaque,kind,(uint16_t)native,&ignored))return 0;
    *out=(uint16_t)native;return 1;
}
static int resource_type(void *opaque,uint16_t instance,uint16_t type,const char *type_name,uint32_t name,const uint8_t **out,uint32_t *size) {
    struct w16ui_binding *b=opaque;
    if(!b->loader)return 0;
    char text[256];const char *named=0;
    if(name>>16) {
        unsigned i=0;
        unsigned limit=65536u-(name&65535);if(limit>sizeof(text))limit=sizeof(text);
        for(;i<limit;i++){if(!read(b,name+i,text+i,1))return 0;if(!text[i])break;}
        if(i==limit)return 0;named=text;name=0;
    }
    for(unsigned i=0;i<W16_MODULES_MAX;i++) {
        struct w16_module *m=&b->loader->modules[i];int match=m->handle==instance;
        if(!m->state)continue;
        for(unsigned j=0;j<W16_TASKS_MAX;j++)if(instance && m->instance[j]==instance)match=1;
        if(!match)continue;
        uint16_t r;uint32_t offset;
        if(w16_res_find(b->loader,i,type,type_name,name,named,&r) || w16_res_locate(b->loader,i,r,&offset,size) ||
           offset>m->size || *size>m->size-offset)return 0;
        *out=m->bytes+offset;return 1;
    }
    return 0;
}
static int resource(void *p,uint16_t instance,uint16_t type,uint32_t name,const uint8_t **out,uint32_t *size) {
    return resource_type(p,instance,type,0,name,out,size);
}
static int named_resource(void *p,uint16_t instance,const char *type,uint32_t name,const uint8_t **out,uint32_t *size) {
    return resource_type(p,instance,0,type,name,out,size);
}
static int file_resource(void *opaque,const char *path,unsigned type,unsigned id,const uint8_t **out,uint32_t *size) {
    struct w16ui_binding *b=opaque;const uint8_t *bytes;uint32_t count;char resolved[W16_MODULE_PATH];
    if(!b->loader || !b->loader->open || b->loader->open(b->loader->open_cookie,path,&bytes,&count,resolved,sizeof(resolved)))return 0;
    return w16ui_ne_resource(bytes,count,type,id,out,size);
}
static int file_image(void *opaque,const char *path,const uint8_t **out,uint32_t *size) {
    struct w16ui_binding *b=opaque;char resolved[W16_MODULE_PATH];
    return b->loader && b->loader->open && !b->loader->open(b->loader->open_cookie,path,out,size,resolved,sizeof(resolved));
}
static int queue_size(void *opaque,unsigned capacity) {
    struct w16ui_binding *b=opaque;
    if(!capacity || capacity>120 || !b->current)return 0;
    for(unsigned i=0;i<b->task_count;i++)if(&b->tasks[i]==b->current){b->queue_capacity[i]=(uint16_t)capacity;return 1;}
    return 0;
}
static uint32_t extent(void *opaque,uint32_t p) {
    struct w16ui_binding *b=opaque;const struct w16_selector *e=w16_sel_entry(b->selectors,p>>16);
    unsigned offset=p&65535;
    if(!e || !(e->flags&W16_SELF_PRESENT) || offset>=e->bytes)return 0;
    uint32_t n=e->bytes-offset;return n>65536u-offset?65536u-offset:n;
}
static int global_lock(void *opaque,uint16_t handle,uint32_t *far,uint32_t *size) {
    struct w16ui_binding *b=opaque;
    *size=w16_global_size(b->globals,handle);
    return *size && !w16_global_lock(b->globals,handle,far);
}
static void global_unlock(void *opaque,uint16_t handle) {
    struct w16ui_binding *b=opaque;bool locked;
    w16_global_unlock(b->globals,handle,&locked);
}
int w16ui_runtime_post_allowed(struct w16ui_binding *b,uint16_t task,uint32_t queued) {
    for(unsigned i=0;i<b->task_count;i++)if((b->tasks[i].flags&W16_TASK_LIVE) && b->tasks[i].handle==task)
        return queued<(b->queue_capacity[i]?b->queue_capacity[i]:8);
    return 0;
}
static int post_allowed(void *opaque,uintptr_t window) {
    struct w16ui_binding *b=opaque;uint32_t tid=b->current?b->current->thread:0;
    if(b->current) {unsigned index=(unsigned)(b->current-b->tasks);if(index<b->task_count && b->native_threads[index])tid=b->native_threads[index];}
    if(window==0xffff)return 0; /* Broadcast needs per-target admission. */
    if(window) {
        uintptr_t address=b->ui->ops.resolve(b,"user32.dll","GetWindowThreadProcessId");
        if(!address)return 0;
        typedef uint32_t (W32API *fn)(HWND,uint32_t *);tid=((fn)address)((HWND)window,0);
    }
    for(unsigned i=0;i<b->task_count;i++)if((b->tasks[i].flags&W16_TASK_LIVE) && (b->native_threads[i]?b->native_threads[i]:b->tasks[i].thread)==tid) {
        uint32_t count;
        return b->queue_count && b->queue_count(b->queue_cookie,b->tasks[i].handle,&count) &&
            w16ui_runtime_post_allowed(b,b->tasks[i].handle,count);
    }
    /* Native windows in another process retain their ordinary USER cap. */
    return tid!=0;
}
static int edit_handle(void *opaque,uintptr_t window,int set,uint16_t *value) {
    struct w16ui_binding *b=opaque;
    if(!b->local)return 0;
    unsigned slot=128;
    for(unsigned i=0;i<128;i++)if(b->edits[i].window==window){slot=i;break;}
    if(slot==128)for(unsigned i=0;i<128;i++)if(!b->edits[i].window){slot=i;break;}
    if(slot==128)return 0;
    if(b->edits[slot].window && b->edits[slot].selector!=b->local->selector)return 0;
    if(set) {
        uint16_t off=w16_local_lock(b->local,*value),size=w16_local_size(b->local,*value);
        if(!off || !size)return 0;
        unsigned n=0;while(n<size && b->local->segment[off+n])n++;
        if(n==size){w16_local_unlock(b->local,*value);return 0;}
        typedef intptr_t (W32API *send_fn)(HWND,unsigned,uintptr_t,intptr_t);
        uintptr_t address=b->ui->ops.resolve(b,"user32.dll","SendMessageA");
        if(!address){w16_local_unlock(b->local,*value);return 0;}
        char *text=allocate(b,n+1);
        if(!text){w16_local_unlock(b->local,*value);return 0;}
        w16_copy(text,b->local->segment+off,n+1);
        w16_local_unlock(b->local,*value);
        ((send_fn)address)((HWND)window,WM_SETTEXT,0,(intptr_t)text);
        release(b,text);
        if(b->ui->dying)return 0;
        if(b->edits[slot].owned && b->edits[slot].handle!=*value)w16_local_free(b->local,b->edits[slot].handle);
        b->edits[slot].handle=*value;b->edits[slot].owned=0;
    } else {
        typedef intptr_t (W32API *send_fn)(HWND,unsigned,uintptr_t,intptr_t);
        uintptr_t address=b->ui->ops.resolve(b,"user32.dll","SendMessageA");
        if(!address)return 0;
        int n=(int)((send_fn)address)((HWND)window,WM_GETTEXTLENGTH,0,0);
        if(n<0 || n>=65534)return 0;
        uint16_t h=b->edits[slot].handle;
        if(h) {
            if(w16_local_size(b->local,h)<(unsigned)n+1){h=w16_local_realloc(b->local,h,n+1,W16_LMEM_MOVEABLE);if(!h)return 0;}
        } else h=w16_local_alloc(b->local,W16_LMEM_MOVEABLE,n+1);
        if(!h)return 0;
        uint16_t off=w16_local_lock(b->local,h);
        if(!off)return 0;
        char *copy=allocate(b,n+1);
        if(!copy){w16_local_unlock(b->local,h);return 0;}
        ((send_fn)address)((HWND)window,WM_GETTEXT,n+1,(intptr_t)copy);
        if(!b->ui->dying && w16_local_size(b->local,h)>=(unsigned)n+1)
            w16_copy(b->local->segment+off,copy,n+1);
        release(b,copy);
        w16_local_unlock(b->local,h);
        b->edits[slot].owned=1;b->edits[slot].handle=h;*value=h;
    }
    b->edits[slot].window=window;b->edits[slot].selector=b->local->selector;return 1;
}
/* fx-win16beta: the calling task's DOS session and environment (KERNEL file functions, SHELL.DoEnvironmentSubst). */
static int task_dos(void *opaque,struct w16ui_dos_regs *r) {
    struct w16ui_binding *b=opaque;
    return b->dos && b->current && b->dos(b->dos_cookie,b->current,r);
}
static uint32_t task_environment(void *opaque) {
    struct w16ui_binding *b=opaque;
    return b->environment && b->current?b->environment(b->dos_cookie,b->current):0;
}
static int builtin_proc(void *opaque,const char *module,uint16_t ordinal,uint32_t *far) {
    struct w16ui_binding *b=opaque;*far=0;
    return b->builtin_proc && b->builtin_proc(b->dos_cookie,module,ordinal,far);
}
static uint32_t driver_load(void *opaque,const char *file,uint16_t *module,uint32_t *proc) {
    struct w16ui_binding *b=opaque;
    return b->driver_load && b->current?b->driver_load(b->dos_cookie,file,module,proc):5;
}
static uint32_t driver_free(void *opaque,uint16_t module) {
    struct w16ui_binding *b=opaque;
    return b->driver_free && b->current?b->driver_free(b->dos_cookie,module):5;
}
int w16ui_runtime_bind(struct w16ui_binding *b,struct w16ui *c) {
    if(!b || !c || !b->selectors || !b->globals || !b->probe || b->task_count>W16_TASKS_MAX)return 0;
    b->ui=c;c->opaque=b;
    c->ops.read=read;c->ops.write=write;c->ops.huge_read=huge_read;c->ops.huge_write=huge_write;
    c->ops.allocate=allocate;c->ops.release=release;c->ops.temporary=temporary;c->ops.free_temporary=free_temporary;
    c->ops.enter16=enter16;c->ops.identity32=identity32;c->ops.identity16=identity16;c->ops.resource=resource;
    c->ops.enter16_typed=enter16_typed;
    c->ops.file_resource=file_resource;c->ops.queue_size=queue_size;c->ops.edit_handle=edit_handle;
    c->ops.file_image=file_image;
    c->ops.named_resource=named_resource;
    c->ops.toolhelp=w16ui_runtime_toolhelp;
    c->ops.kernel=w16ui_runtime_kernel;c->ops.invoke_words=invoke_words;c->ops.library_instance=library_instance;
    if(b->queue_count)c->ops.post_allowed=post_allowed;
    if(b->dos){c->ops.task_dos=task_dos;c->ops.task_environment=task_environment;}
    if(b->builtin_proc)c->ops.builtin_proc=builtin_proc;
    if(b->driver_load && b->driver_free){c->ops.driver_load=driver_load;c->ops.driver_free=driver_free;}
    c->ops.extent=extent;c->ops.global_lock=global_lock;c->ops.global_unlock=global_unlock;
    if(!c->ops.callback && !c->ops.revoke) {
        c->ops.callback=w16ui_runtime_make_callback;c->ops.revoke=w16ui_runtime_revoke_callback;
        c->ops.callback_typed=w16ui_runtime_make_callback_as;
    }
    if(!c->ops.stub16 && !c->ops.free_stub16) {
        c->ops.stub16=w16ui_runtime_make_stub;c->ops.free_stub16=w16ui_runtime_revoke_stub;
    }
    return 1;
}
void w16ui_runtime_unbind(struct w16ui_binding *b) {
    if(!b || !b->ui)return;
    w16ui_shutdown(b->ui);
    for(unsigned i=0;i<128;i++)if(b->edits[i].window) {
        if(b->local && b->local->selector==b->edits[i].selector && b->edits[i].owned)w16_local_free(b->local,b->edits[i].handle);
        b->edits[i].window=0;
    }
}
