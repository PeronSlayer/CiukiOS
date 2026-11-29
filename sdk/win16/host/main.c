/* CiukiOS PE32 executable host and real memory/thread/wait/RUN services.
 * SPDX-License-Identifier: MIT */
#include "host.h"
#include "prndrv.h"
#include <w32/shell.h>
#include <w32/win16_thunk.h>
#include <w32/user_surface.h>
#include <ciuki/w32_transport.h>
#include <ciuki/w32_diagnostics.h>
HANDLE W32API GetModuleHandleA(const char *);
HANDLE W32API LoadLibraryA(const char *);
void W32API ExitProcess(DWORD);
DWORD W32API WaitForSingleObject(HANDLE,DWORD);
BOOL W32API CloseHandle(HANDLE);
int W32API WideCharToMultiByte(UINT,DWORD,const WCHAR *,int,char *,int,const char *,BOOL *);
char *W32API GetEnvironmentStringsA(void);
BOOL W32API FreeEnvironmentStringsA(char *);
struct native_host {
    struct w16_host host;
    struct w16_gate gate;
    HANDLE workers[W16_TASKS_MAX];
    struct {struct native_host *host;unsigned task;} work[W16_TASKS_MAX];
    struct {uint32_t tid,depth;} waits[W16_TASKS_MAX];
    struct {char name[W16_MODULE_PATH];const uint8_t *bytes;uint32_t size;} files[W16_MODULES_MAX];
    uint32_t file_count;
    volatile uint32_t worker_count;
    uint32_t primary_thread,primary_exit;
    char application[W16_MODULE_PATH];
    const char *tail;          /* the program's argument tail (entry's command line) */
    int is5;                   /* an admitted InstallShield 5 stub (is5_image) */
    volatile uint32_t launches; /* Win32 programs this host started (launch_pe) */
    uint16_t dos_backing;
    uint16_t dos_psp[W16_TASKS_MAX];
};
static struct native_host *active;
static void import_trace(const char *kind,const char *module,unsigned ordinal,const char *name) {
    char text[128];unsigned at=0;
    if(name && *name)while(*name && at+1<sizeof(text))text[at++]=*name++;
    else {
        if(at+1<sizeof(text))text[at++]='#';
        char digits[10];unsigned count=0;do{digits[count++]=(char)('0'+ordinal%10);ordinal/=10;}while(ordinal);
        while(count && at+1<sizeof(text))text[at++]=digits[--count];
    }
    text[at]=0;w32_diag(kind,module,text);
}
/* fx-wormsinst: the last 16-bit import the guest called, kept for the
 * exception record (the offset alone cannot say which call faulted). */
static char last_module[12];static volatile unsigned last_ordinal;
static void remember(const char *module,unsigned ordinal) {
    unsigned i=0;while(module && module[i] && i+1<sizeof(last_module)){last_module[i]=module[i];i++;}
    last_module[i]=0;last_ordinal=ordinal;
}
static void trace(void *p,const char *module,unsigned ordinal,const char *name) {(void)p;remember(module,ordinal);import_trace("lookup",module,ordinal,name);}
static void demand(void *p,const char *module,unsigned ordinal,const char *name,int ok) {(void)p;import_trace(ok?"lookup":"lookup-miss",module,ordinal,name);}
static struct ciuki_w32_header header(uint32_t operation,uint32_t bytes) {
    return (struct ciuki_w32_header){1,bytes,operation,0};
}
static uint32_t gate(uint32_t n,uintptr_t a,uint32_t b,uint32_t c) {
    (void)c;if(n!=W16_SYS_W32)return 0xc000000du;
    return (uint32_t)w32_ciuki_call((void *)a,b);
}
static int probe(void *p,uint32_t address,uint32_t bytes,int write) {
    (void)p;
    if(!bytes || address<CIUKI_W32_LOW || address>=CIUKI_W32_APP_LIMIT ||
       bytes>CIUKI_W32_APP_LIMIT-address)return 0;
    while(bytes) {
        struct ciuki_w32_memory_info info;
        if(VirtualQuery((void *)(uintptr_t)address,&info,sizeof(info))!=sizeof(info) || info.state!=0x1000 ||
           info.protect&0x101u || (write && !(info.protect&0xccu)))return 0;
        uint32_t available=info.region_size-(address-info.base);
        if(!available)return 0;
        if(available>=bytes)return 1;
        address+=available;bytes-=available;
    }
    return 1;
}
static uint32_t commit(void *p,uint32_t bytes,uint32_t *linear) {
    (void)p;void *at=VirtualAlloc(0,bytes,0x3000,0x40);
    if(!at)return 8;*linear=(uint32_t)(uintptr_t)at;return 0;
}
static uint32_t commit_at(void *p,uint32_t linear,uint32_t bytes) {
    (void)p;return VirtualAlloc((void *)(uintptr_t)linear,bytes,0x1000,0x40)?0:8;
}
static uint32_t release(void *p,uint32_t linear,uint32_t bytes) {
    (void)p;
    return VirtualFree((void *)(uintptr_t)linear,linear<W16_ARENA_END?bytes:0,linear<W16_ARENA_END?0x4000:0x8000)?0:87;
}
static uint8_t *pointer(void *p,uint32_t linear,uint32_t bytes) {
    return probe(p,linear,bytes,0)?(uint8_t *)(uintptr_t)linear:0;
}
static void *allocate(void *p,uint32_t bytes){(void)p;return HeapAlloc(GetProcessHeap(),8,bytes);}
static void deallocate(void *p,void *block){(void)p;HeapFree(GetProcessHeap(),0,block);}
static const struct w16_memory_ops memory={commit,commit_at,release,pointer,allocate,deallocate};
static uint32_t tid(void *p){(void)p;return (uint32_t)(uintptr_t)NtCurrentTeb()->ClientId.UniqueThread;}
static void wait_word(void *p,volatile uint32_t *word,uint32_t value) {
    (void)p;struct ciuki_w32_word_args a={.header=header(W32_WORD,sizeof(a)),.address=(uint32_t)(uintptr_t)word,.expected=value};
    w32_ciuki_call(&a,sizeof(a));
}
static void wake_word(void *p,volatile uint32_t *word) {
    (void)p;struct ciuki_w32_word_args a={.header=header(W32_WORD,sizeof(a)),.address=(uint32_t)(uintptr_t)word,.wake=1};
    w32_ciuki_call(&a,sizeof(a));
}
static void nudge(void *p,uint32_t thread) {
    (void)p;(void)PostThreadMessageA(thread,W16UI_WAKE_MESSAGE,W16UI_WAKE_PARAM,0);
}
static void ack_nudge(void *p) {
    (void)p;MSG message;
    while(PeekMessageA(&message,0,W16UI_WAKE_MESSAGE,W16UI_WAKE_MESSAGE,0) &&
          !message.hwnd && message.wParam==W16UI_WAKE_PARAM && !message.lParam)
        PeekMessageA(&message,0,W16UI_WAKE_MESSAGE,W16UI_WAKE_MESSAGE,1);
}
static void pause_cpu(void *p){(void)p;Sleep(0);}
static uintptr_t resolve(void *p,const char *module,const char *name) {
    (void)p;HANDLE library=GetModuleHandleA(module);if(!library)library=LoadLibraryA(module);
    return library?(uintptr_t)GetProcAddress(library,name):0;
}
/* fx-bc-w16c round 2, contract D02 amendment: generic/flat thunk 32-bit
 * DLLs load into this host process and run as native flat code. */
static uint32_t load32(void *p,const char *path,uint32_t file,uint32_t flags) {
    (void)p;return (uint32_t)(uintptr_t)LoadLibraryExA(path,(HANDLE)(uintptr_t)file,flags);
}
static uint32_t free32(void *p,uint32_t module){(void)p;return FreeLibrary((HANDLE)(uintptr_t)module)?1:0;}
static uint32_t proc32(void *p,uint32_t module,const char *name,uint32_t ordinal) {
    (void)p;return (uint32_t)(uintptr_t)GetProcAddress((HANDLE)(uintptr_t)module,name?name:(const char *)(uintptr_t)ordinal);
}
/* Pushes the arguments right to left and calls the target; ESP comes back
 * from a callee-saved register, so a stdcall target (callee pops) and a
 * cdecl one (caller pops) both return to a balanced stack. */
static uint32_t call32(void *p,uint32_t proc,const uint32_t *arguments,unsigned count,int cdecl_target) {
    (void)p;(void)cdecl_target;uint32_t result=0;
#if defined(__i386__)
    __asm__ volatile(
        "movl %%esp,%%esi\n\t"
        "testl %%ecx,%%ecx\n\t"
        "jz 2f\n"
        "1:\n\t"
        "pushl -4(%%edx,%%ecx,4)\n\t"
        "decl %%ecx\n\t"
        "jnz 1b\n"
        "2:\n\t"
        "cld\n\t"
        "call *%%ebx\n\t"
        "movl %%esi,%%esp"
        : "=a"(result),"+c"(count),"+d"(arguments)
        : "b"(proc)
        : "esi","edi","memory","cc");
#else
    (void)proc;(void)arguments;(void)count; /* host-model builds of this file (tests) */
#endif
    return result;
}
/* Flat thunk 16->32 body call (Wine 10.0 winebuild relay.c,
 * CallFrom16Thunk): EBX = flat 16-bit frame (EBX+22 = first argument),
 * EBP = the slot of the return address on the 32-bit stack. The body
 * returns EAX/EDX (DX:AX for the 16-bit caller) and CL = bytes to pop. */
uint32_t w16_call_sl(uint32_t target,uint32_t frame,uint32_t *registers);
#if defined(__i386__)
__asm__(".text\n.globl _w16_call_sl\n_w16_call_sl:\n"
    "pushl %ebp\npushl %ebx\npushl %esi\npushl %edi\n"
    "movl 20(%esp),%eax\nmovl 24(%esp),%ebx\nmovl %esp,%esi\n"
    "cld\nleal -4(%esp),%ebp\ncall *%eax\n"
    "movl %esi,%esp\nmovl 28(%esp),%esi\nmovl %edx,(%esi)\nmovl %ecx,4(%esi)\n"
    "popl %edi\npopl %esi\npopl %ebx\npopl %ebp\nret\n");
#else
uint32_t w16_call_sl(uint32_t target,uint32_t frame,uint32_t *registers){(void)target;(void)frame;registers[0]=registers[1]=0;return 0;}
#endif
static uint32_t call_sl(void *p,uint32_t target,uint32_t frame,uint32_t *edx,uint32_t *ecx) {
    (void)p;uint32_t registers[2];uint32_t eax=w16_call_sl(target,frame,registers);
    *edx=registers[0];*ecx=registers[1];return eax;
}
/* KERNEL32 ThunkConnect32, QT_Thunk/FT_Thunk and MapLS/UnMapLS/MapSL reach
 * the Win16 runtime of this process through the provider table it
 * registers (w32/win16_thunk.h); other Win32 processes have no Win16
 * runtime in their address space and fail those calls. */
static UINT W32API connect32(void *data,const char *name,const char *module16,const char *module32,HANDLE module,DWORD reason) {
    return active?w16_host_thunk_connect32(&active->host,(uint32_t)(uintptr_t)data,(uint32_t)(uintptr_t)name,module16,module32,
        (uint32_t)(uintptr_t)module,reason):0;
}
static uint32_t W32API call16(struct ciuki_win16_call *c) {
    if(!active || !c)return 87;
    struct w16_call16 call={c->target,c->args,c->bytes,c->map,c->eax,c->ebx,c->ecx,c->edx,c->esi,c->edi,0,c->copy_back,0,c->flags};
    uint32_t error=w16_host_call16(&active->host,&call);
    c->eax=call.eax;c->ebx=call.ebx;c->ecx=call.ecx;c->edx=call.edx;c->popped=call.popped;c->esp=call.esp;return error;
}
static uint32_t W32API map_ls(uint32_t linear){return active?w16_host_map_ls(&active->host,linear):0;}
static void W32API unmap_ls(uint32_t segptr){if(active)w16_host_unmap_ls(&active->host,segptr);}
static uint32_t W32API map_sl(uint32_t segptr){return active?w16_host_map_sl(&active->host,segptr):0;}
static const struct ciuki_win16_thunk_provider thunk_provider={sizeof(thunk_provider),connect32,call16,map_ls,unmap_ls,map_sl};
static int same(const char *a,const char *b){while(*a && w16_upper(*a)==w16_upper(*b)){a++;b++;}return !*a && !*b;}
DWORD W32API GetSystemDirectoryA(char *,DWORD);
DWORD W32API GetWindowsDirectoryA(char *,DWORD);
DWORD W32API GetEnvironmentVariableA(const char *,char *,DWORD);
DWORD W32API GetFileAttributesA(const char *);
DWORD W32API GetFullPathNameA(const char *,DWORD,char *,char **);
static int native_probe(void *p,const char *candidate,char *out,uint32_t cap) {
    (void)p;DWORD attributes=GetFileAttributesA(candidate);
    if(attributes==0xffffffffu || (attributes&0x10))return 0;
    char *part;DWORD n=GetFullPathNameA(candidate,cap,out,&part);
    return n && n<cap;
}
/* fx-is5win16: modules and programs are found in the Windows 3.1 order
 * (w16_search, search.c): current directory, Windows, system, the current
 * task's directory, PATH. The task's directory is that of the task loading
 * the module; a dependency opened before its task is published uses the
 * LOADING executable's path, as before. */
static uint32_t find_image(struct native_host *n,const char *name,char *resolved) {
    const char *application=n->application;
    if(n->host.binding.current) {
        unsigned task=(unsigned)(n->host.binding.current-n->host.tasks);
        if(task<W16_TASKS_MAX)application=n->host.loader.modules[n->host.state[task].slot].path;
    }
    /* Dependencies are opened before the new task is published. Its EXE
     * already owns a LOADING module record with the resolved pathname. */
    for(unsigned i=0;i<W16_MODULES_MAX;i++) {
        struct w16_module *m=&n->host.loader.modules[i];
        if(m->state==W16_MOD_LOADING && !m->library)application=m->path;
    }
    char windows[W16_MODULE_PATH],system[W16_MODULE_PATH];uint32_t size;
    if(!(size=GetWindowsDirectoryA(windows,sizeof(windows))) || size>=sizeof(windows))windows[0]=0;
    if(!(size=GetSystemDirectoryA(system,sizeof(system))) || size>=sizeof(system))system[0]=0;
    char *path=0;
    if((size=GetEnvironmentVariableA("PATH",0,0)) && size<=32768 && (path=HeapAlloc(GetProcessHeap(),0,size))) {
        uint32_t copied=GetEnvironmentVariableA("PATH",path,size);
        if(!copied || copied>=size)path[0]=0;
    }
    uint32_t found=w16_search(name,".DLL",application,windows,system,path,native_probe,0,resolved,W16_MODULE_PATH);
    if(path)HeapFree(GetProcessHeap(),0,path);
    if(!found)return 0;
    unsigned length=0;while(resolved[length])length++;
    return length;
}
static uint32_t open_image(void *p,const char *name,const uint8_t **bytes,uint32_t *size,char *path,uint32_t capacity) {
    struct native_host *n=p;char resolved[W16_MODULE_PATH];
    /* Use the guest's application directory, never the PE host directory. */
    uint32_t length=find_image(n,name,resolved);
    if(!length)return 126;
    if(length>=sizeof(resolved) || length+1>capacity)return 87;
    for(unsigned i=0;i<n->file_count;i++)if(same(resolved,n->files[i].name)) {
        *bytes=n->files[i].bytes;*size=n->files[i].size;w16_copy(path,n->files[i].name,length+1);return 0;
    }
    if(n->file_count==W16_MODULES_MAX) {
        for(unsigned i=0;i<n->file_count;) {
            int live=0;for(unsigned j=0;j<W16_MODULES_MAX;j++)
                if(n->host.loader.modules[j].state && n->host.loader.modules[j].bytes==n->files[i].bytes)live=1;
            if(live){i++;continue;}
            VirtualFree((void *)n->files[i].bytes,0,0x8000);
            n->files[i]=n->files[--n->file_count];
        }
        if(n->file_count==W16_MODULES_MAX)return 8;
    }
    struct ciuki_w32_loader_args a={.header=header(W32_LOADER,sizeof(a)),.action=W32_LDR_OPEN,.path=(uint32_t)(uintptr_t)resolved};
    if(w32_ciuki_call(&a,sizeof(a)))return 126;
    unsigned slot=n->file_count++;w16_copy(n->files[slot].name,resolved,length+1);
    n->files[slot].bytes=*bytes=(const uint8_t *)(uintptr_t)a.address;n->files[slot].size=*size=a.bytes;
    w16_copy(path,resolved,length+1);return 0;
}
static int queue_count(void *p,uint32_t thread,uint32_t *count) {
    (void)p;struct ciuki_w32_message_args a={.header=header(W32_MESSAGE,sizeof(a)),.action=W32_MSG_STATUS,.tid=thread};
    if(w32_ciuki_call(&a,sizeof(a)) || a.error)return 0;
    *count=a.token;return 1;
}
static uint32_t dos(void *p,struct w16_task *task,struct ciuki_w32_win16_args *frame) {
    struct native_host *n=p;unsigned index=(unsigned)(task-n->host.tasks);
    if(index>=W16_TASKS_MAX)return 87;
    struct ciuki_w32_win16_dos_args a={.header=header(W32_WIN16_DOS,sizeof(a)),.psp=task->psp};
    if(!frame) {
        if(!n->dos_psp[index])return 0;
        a.action=W32_W16_DOS_CLOSE;w32_ciuki_call(&a,sizeof(a));n->dos_psp[index]=0;return a.error;
    }
    if(!n->dos_psp[index]) {
        if(!n->dos_backing) {
            uint32_t error=w16_global_alloc(&n->host.globals,0,16384,0,&n->dos_backing);if(error)return error;
        }
        a.action=W32_W16_DOS_OPEN;a.backing=n->dos_backing;
        if(w32_ciuki_call(&a,sizeof(a)))return 5;
        if(a.error)return a.error;n->dos_psp[index]=task->psp;
    }
    a.action=W32_W16_DOS_CALL;a.backing=0;a.error=0;
    a.ax=(uint16_t)frame->eax;a.bx=(uint16_t)frame->ebx;a.cx=(uint16_t)frame->ecx;a.dx=(uint16_t)frame->edx;
    a.ds=frame->ds;a.es=frame->es;a.si=(uint16_t)frame->esi;a.di=(uint16_t)frame->edi;a.bp=(uint16_t)frame->ebp;a.flags=(uint16_t)frame->eflags;
    if(w32_ciuki_call(&a,sizeof(a)))return 5;
    if(a.error)return a.error;
    frame->eax=(frame->eax&0xffff0000u)|a.ax;frame->ebx=(frame->ebx&0xffff0000u)|a.bx;
    frame->ecx=(frame->ecx&0xffff0000u)|a.cx;frame->edx=(frame->edx&0xffff0000u)|a.dx;
    frame->esi=(frame->esi&0xffff0000u)|a.si;frame->edi=(frame->edi&0xffff0000u)|a.di;
    frame->ebp=(frame->ebp&0xffff0000u)|a.bp;frame->ds=a.ds;frame->es=a.es;
    frame->eflags=(frame->eflags&~1u)|(a.flags&1u);return 0;
}
static void before_block(void) {
    struct native_host *n=active;if(!n)return;uint32_t thread=tid(n);
    for(unsigned i=0;i<W16_TASKS_MAX;i++)if(n->host.state[i].tid==thread) {
        w16_host_before_wait(&n->host,&n->waits[i].depth);return;
    }
}
static void after_block(void) {
    struct native_host *n=active;if(!n)return;uint32_t thread=tid(n);
    for(unsigned i=0;i<W16_TASKS_MAX;i++)if(n->host.state[i].tid==thread) {
        uint32_t depth=n->waits[i].depth;n->waits[i].depth=0;w16_host_after_wait(&n->host,depth);
        return;
    }
}
static const struct u32_wait_hooks hooks={1,before_block,after_block};
static void host_record(const char *path,const char *step,uint32_t error,int is5);
static void is5_fallback(const char *path,const char *tail,const char *reason);
static void host_reason(char reason[48],const char *step,uint32_t error);
static DWORD W32API worker_main(void *p) {
    /* The owner publishes tid and all task state before `start`. */
    struct {struct native_host *host;unsigned task;} *work=p;
    struct w16_host_state *s=&work->host->host.state[work->task];
    while(!__atomic_load_n(&s->start,__ATOMIC_ACQUIRE))wait_word(work->host,&s->start,0);
    struct native_host *n=work->host;
    uint32_t error=w16_host_execute(&n->host,work->task);
    if(error) {
        /* fx-wormsw16: the task could not run to its end (a refused RUN,
         * callback depth, memory): the step and error are recorded, and an
         * IS5 stub that has not started its 32-bit engine yet still gets
         * the bootstrap; otherwise the process ends with the error. */
        uint32_t code=n->host.failure?0xc0000005u:error;
        host_record(n->application,"win16-execute",code,n->is5);
        if(n->is5 && !__atomic_load_n(&n->launches,__ATOMIC_ACQUIRE)) {
            char reason[48];host_reason(reason,"win16-execute",code);is5_fallback(n->application,n->tail,reason);
        }
        ExitProcess(code);
    }
    uint32_t result=s->exit_code;
    if(tid(n)==n->primary_thread)n->primary_exit=result;
    __atomic_sub_fetch(&n->worker_count,1,__ATOMIC_RELEASE);
    wake_word(n,&n->worker_count);
    return result;
}
static void reap(void *p,unsigned i) {
    struct native_host *n=p;
    if(n->workers[i]){WaitForSingleObject(n->workers[i],0xffffffffu);CloseHandle(n->workers[i]);n->workers[i]=0;}
}
static uint32_t worker(void *p,struct w16_host *h,unsigned i,uint32_t *thread) {
    (void)h;struct native_host *n=p;n->work[i].host=n;n->work[i].task=i;
    __atomic_add_fetch(&n->worker_count,1,__ATOMIC_RELAXED);
    n->workers[i]=CreateThread(0,0,worker_main,&n->work[i],0,thread);
    if(!n->workers[i]){__atomic_sub_fetch(&n->worker_count,1,__ATOMIC_RELEASE);return 8;}
    if(!n->primary_thread)n->primary_thread=*thread;return 0;
}
/* win16fix: one serial record per host when USER declines a nested callback level
 * (w16ui_call16_as past W16UI_DEPTH): "[win32] warning check=win16-callback-depth:8
 * module=PROGRAM pid=P tid=T". The program goes on; the record names the bound it met. */
static void ui_diagnostic(void *p,const char *reason,uint32_t error) {
    struct native_host *n=p;static volatile uint32_t logged;
    if(__atomic_exchange_n(&logged,1u,__ATOMIC_ACQ_REL))return;
    char text[64];unsigned at=0;
    for(const char *q=reason;*q && at+12<sizeof(text);q++)text[at++]=*q;
    text[at++]=':';char digits[10];unsigned d=0;do{digits[d++]=(char)('0'+error%10);error/=10;}while(error);
    while(d)text[at++]=digits[--d];
    text[at]=0;
    w32_diag("warning",n->application[0]?n->application:"win16host.exe",text);
}
static void fault(void *p,const struct ciuki_w32_win16_args *f,const char *name) {
    struct native_host *n=p;
    /* win16fix: the serial log names the stopped step, the USER bridge's reason and its
     * error, "[win32] warning check=STEP:REASON:ERROR module=PROGRAM pid=P tid=T"
     * (kernel diagnostics.c accepts "warning"; the former event "win16" was dropped there,
     * so the trial machine's crash record carried no cause: upd12f worms-2214.log). */
    {
        char text[112];unsigned at=0;
        const char *parts[2]={name?name:"win16-runtime",n->host.ui.reason?n->host.ui.reason:"-"};
        for(unsigned k=0;k<2;k++){
            if(k && at+1<sizeof(text))text[at++]=':';
            for(const char *q=parts[k];*q && at+1<sizeof(text);q++)text[at++]=*q;
        }
        char digits[10];unsigned d=0;uint32_t value=n->host.ui.error;
        do{digits[d++]=(char)('0'+value%10);value/=10;}while(value);
        if(at+1<sizeof(text))text[at++]=':';
        while(d && at+1<sizeof(text))text[at++]=digits[--d];
        text[at]=0;
        w32_diag("warning",n->application[0]?n->application:"win16host.exe",text);
    }
    if(!f)return;
    struct ciuki_w32_win16_fault fault={.version=1,.vector=f->vector,.error_code=f->error_code,.address=f->address,
        .cs=f->cs,.ip=(uint16_t)f->eip,.ss=f->ss,.sp=(uint16_t)f->esp,.ds=f->ds,.es=f->es};
    for(unsigned i=0;i<W16_MODULES_MAX;i++)if(n->host.loader.modules[i].state) {
        const struct w16_module *m=&n->host.loader.modules[i];
        for(unsigned s=0;s<m->image->segment_count;s++)if(m->seg_selector[s]==f->cs) {
            w16_copy(fault.module,m->name,9);fault.segment=(uint8_t)(s+1);
        }
    }
    int32_t stub=w16_stubs_lookup(&n->host.stubs,f->cs,(uint16_t)f->eip);
    if(stub>0) {
        const struct w16_export *e=n->host.stubs.entries[stub].export_entry;
        unsigned i=0;while(e->module[i] && i<8){fault.thunk_module[i]=e->module[i];i++;}fault.thunk_ordinal=e->ordinal;
    }
    struct ciuki_w32_context context={.eax=f->eax,.ebx=f->ebx,.ecx=f->ecx,.edx=f->edx,.esi=f->esi,
        .edi=f->edi,.ebp=f->ebp,.esp=f->esp,.eip=f->eip,.eflags=f->eflags};
    struct ciuki_w32_report_args report={.header=header(W32_REPORT,sizeof(report)),.action=W32_REPORT_WIN16_FAULT,
        .code=0xc0000005u,.context=(uint32_t)(uintptr_t)&context,.buffer=(uint32_t)(uintptr_t)&fault,.bytes=sizeof(fault)};
    w32_ciuki_call(&report,sizeof(report));
}
static uint32_t launch_pe(void *p,const char *command,uint16_t show) {
    struct native_host *host=p;struct shell_startup startup={.size=sizeof(startup),.flags=1,.show=show};struct shell_process process;
    char copy[512];unsigned n=0;while(command[n] && n+1<sizeof(copy)){copy[n]=command[n];n++;}copy[n]=0;
    if(command[n])return 2;
    if(!CreateProcessA(0,copy,0,0,0,0,0,0,&startup,&process))return GetLastError();
    if(host)__atomic_add_fetch(&host->launches,1,__ATOMIC_RELEASE);
    CloseHandle(process.thread);CloseHandle(process.process);return 33;
}
/* fx-is5win16: an InstallShield 5 stub runs here, on the Win16 host
 * (the Win16 contract's original-execution gate). The kernel admits the
 * same images (proc/win32/is5boot.h): a Windows NE with SETUP.INS and an
 * _INST32?.EX_ engine archive beside it, or _ISDEL.EXE. When the stub or
 * its _SETUP.DLL imports a KERNEL/USER/GDI/... entry this host does not
 * export, the stub would stop at an undefined dynalink; the substitute
 * bootstrap (/System/Win32/is5boot.exe) then starts the original 32-bit
 * engine instead, with the record
 *   [win32] is5 path=fallback reason=missing-import:MODULE.entry module=...
 * and this process ends with the bootstrap's exit code. */
DWORD W32API GetExitCodeProcess(HANDLE,DWORD *);
static int is5_sibling(const char *path,const char *name,char *out) {
    unsigned end=0,n=0;for(unsigned i=0;path[i];i++)if(path[i]=='\\' || path[i]=='/' || path[i]==':')end=i+1;
    if(end+13>W16_MODULE_PATH)return 0;
    for(;n<end;n++)out[n]=path[n];
    for(unsigned i=0;name[i];i++)out[n++]=name[i];
    out[n]=0;return GetFileAttributesA(out)!=0xffffffffu;
}
static int is5_image(const char *path) {
    char sibling[W16_MODULE_PATH];const char *base=path;
    for(const char *q=path;*q;q++)if(*q=='\\' || *q=='/' || *q==':')base=q+1;
    if(same(base,"_ISDEL.EXE"))return 1;
    if(!is5_sibling(path,"SETUP.INS",sibling))return 0;
    static const char *const archives[]={"_INST32I.EX_","_INST32A.EX_","_INST32M.EX_","_INST32P.EX_"};
    for(unsigned i=0;i<4;i++)if(is5_sibling(path,archives[i],sibling))return 1;
    return 0;
}
/* Starts the substitute bootstrap with the stub's own path and argument
 * tail and ends this process with its exit code. */
static void is5_fallback(const char *path,const char *tail,const char *reason) {
    w32_diag("is5",path,reason);
    char command[512];unsigned c=0;command[c++]='"';
    for(unsigned i=0;path[i] && c+3<sizeof(command);i++)command[c++]=path[i];
    command[c++]='"';
    if(*tail && c+1<sizeof(command))command[c++]=' ';
    for(unsigned i=0;tail[i] && c+1<sizeof(command);i++)command[c++]=tail[i];
    command[c]=0;
    struct shell_startup startup={.size=sizeof(startup)};struct shell_process process;
    if(!CreateProcessA("C:\\System\\Win32\\is5boot.exe",command,0,0,0,0,0,0,&startup,&process))ExitProcess(GetLastError());
    CloseHandle(process.thread);
    DWORD code=0;WaitForSingleObject(process.process,0xffffffffu);
    if(!GetExitCodeProcess(process.process,&code))code=1;
    CloseHandle(process.process);ExitProcess(code);
}
/* The stub's and its _SETUP.DLL's builtin imports, before the stub runs. */
static void is5_check(struct native_host *n,const char *path,const uint8_t *bytes,uint32_t size,const char *tail) {
    char missing[64],reason[96],sibling[W16_MODULE_PATH],resolved[W16_MODULE_PATH];
    uint32_t result=w16_host_missing_import(&n->host,bytes,size,missing,sizeof(missing));
    const uint8_t *dll;uint32_t dll_size;
    if(!result && is5_sibling(path,"_SETUP.DLL",sibling) && !open_image(n,sibling,&dll,&dll_size,resolved,sizeof(resolved)))
        result=w16_host_missing_import(&n->host,dll,dll_size,missing,sizeof(missing));
    if(result!=1)return;
    const char prefix[]="missing-import:";unsigned at=0;
    for(;prefix[at];at++)reason[at]=prefix[at];
    for(unsigned i=0;missing[i] && at+1<sizeof(reason);i++)reason[at++]=missing[i];
    reason[at]=0;
    is5_fallback(path,tail,reason);
}
static int ansi(const UNICODE_STRING *text,char *out,unsigned capacity) {
    if(text->Length/2>=capacity)return 0;
    int n=WideCharToMultiByte(0,0,text->Buffer,text->Length/2,out,(int)capacity-1,0,0);
    if(n<0 || (!n && text->Length))return 0;out[n]=0;return 1;
}
/* fx-is5win16b: every way this host can stop before an admitted
 * InstallShield 5 stub runs (host initialisation or USER binding refused,
 * the stub unreadable, the Win16 loader refusing it) takes the logged
 * fallback with the step and its error, never a silent exit:
 *   reason=win16-host-init:N | win16-host-bind:N | win16-open-error:N |
 *          win16-load-error:N | missing-import:MODULE.entry
 * fx-wormsw16: every program, IS5 or not, first records the stop
 *   [win32] win16 host-stop reason=STEP:N[:is5] module=NAME pid=P
 * (kernel diagnostics.c, accepted once from a Win16 host): on the trial
 * machine the IS5 stub's host exited with 8 and no record at all. */
static void host_reason(char reason[48],const char *step,uint32_t error) {
    unsigned at=0;
    while(step[at] && at<32){reason[at]=step[at];at++;}
    reason[at++]=':';
    char digits[10];unsigned d=0;uint32_t value=error;
    do{digits[d++]=(char)('0'+value%10);value/=10;}while(value);
    while(d)reason[at++]=digits[--d];
    reason[at]=0;
}
static void host_record(const char *path,const char *step,uint32_t error,int is5) {
    char reason[48];host_reason(reason,step,error);
    if(is5){unsigned at=0;while(reason[at])at++;const char *mark=":is5";for(unsigned i=0;mark[i];i++)reason[at++]=mark[i];reason[at]=0;}
    w32_diag("win16-stop",path,reason);
}
static void host_stop(int is5,const char *path,const char *tail,const char *step,uint32_t error) {
    host_record(path,step,error,is5);
    if(!is5)ExitProcess(error);
    char reason[48];host_reason(reason,step,error);is5_fallback(path,tail,reason);
}
/* fx-wormsinst: the host itself taking an exception (a defect of this
 * host, the kernel's Win16 services or a native adapter, on any thread).
 * Trial machine upd12a, Worms Armageddon CD: the stub's host crashed
 * (c0000005, "install.exe has performed an illegal operation") after its
 * first 16-bit calls and the install ended there, because only errors the
 * host RETURNS reached the logged is5boot fallback. The process-wide
 * unhandled-exception filter now takes the same road for an admitted IS5
 * stub that has not started its 32-bit engine yet: one record naming the
 * faulting offset, then the bootstrap runs the install. Any other program
 * keeps the record and the normal crash report. */
static struct {const char *path,*tail;int is5;struct native_host *host;volatile uint32_t entered;} crash_state;
static LONG W32API host_exception(struct w32_exception_pointers *p) {
    if(__atomic_exchange_n(&crash_state.entered,1,__ATOMIC_ACQ_REL) || !crash_state.path)return 0;
    uint32_t code=p && p->ExceptionRecord?p->ExceptionRecord->ExceptionCode:0,eip=p && p->ContextRecord?p->ContextRecord->Eip:0;
    /* The offset inside the host image (base 0x400000) is the number; a
     * code other than an access violation is its own step. */
    const char *step=code==0xc0000005u?"win16-exception":"win16-exception-code";
    uint32_t value=code==0xc0000005u?(eip>=0x400000u?eip-0x400000u:eip):code;
    host_record(crash_state.path,step,value,crash_state.is5);
    if(crash_state.is5 && crash_state.host && !__atomic_load_n(&crash_state.host->launches,__ATOMIC_ACQUIRE)) {
        char reason[96];host_reason(reason,step,value);
        /* ":last-MODULE.ORDINAL": the guest's most recent import call. */
        unsigned at=0;while(reason[at])at++;
        const char mark[]=":last-";for(unsigned i=0;mark[i];i++)reason[at++]=mark[i];
        for(unsigned i=0;last_module[i] && at<sizeof(reason)-12;i++)reason[at++]=last_module[i];
        reason[at++]='.';
        char digits[10];unsigned d=0,v=last_ordinal;do{digits[d++]=(char)('0'+v%10);v/=10;}while(d<10 && v);
        while(d)reason[at++]=digits[--d];
        reason[at]=0;
        is5_fallback(crash_state.path,crash_state.tail,reason);
    }
    crash_state.entered=0;   /* the normal report follows; a second fault is recorded again */
    return 0;
}
/* fx-pointprint c28: the spooler's printer-driver mode. Windows 98 spools GDI output for non-PostScript printers as
 * enhanced metafiles that the 32-bit spooler plays back through the printer driver in a background thread (Resource Kit
 * ch. 11, "Enhanced Metafile Spooling"). The CiukiOS spooler (apps/libprint/w16render.c) starts the installed Win16
 * driver itself, as this host's image, with the command tail
 *   /PRINTDRIVER "<spooled EMF>" "<device output>" "<device name>" "<port>" "<document title>" [/DEVMODE "<file>"]
 *                [/DEFAULTDEVMODE "<file>"] [/PRINTERDATA "<file>"] [/POSTSCRIPT]
 * The host gives the driver a service task, enables it for the device and port, plays the EMF through its DDI
 * (prndrv.c) and writes what the driver sends to GDI's Print Manager functions (OpenJob/WriteSpool...) to the device
 * output file, which the spooler then delivers as RAW data. DeleteJob (ABORTDOC, a failed page) removes the file; the
 * exit code is 0 only when the driver closed the job (CloseJob) and the playback succeeded, 1 otherwise (the error is in the
 * host record, "win16-print-driver-failed"). */
struct spool_file {HANDLE file;const char *path;int open,committed,failed;};
static int32_t spool_open(void *p,const char *output,const char *title,uint16_t dc) {
    (void)output;(void)title;(void)dc;struct spool_file *s=p;
    if(s->open || s->committed)return W16_SP_ERROR;
    s->file=CreateFileA(s->path,0x40000000u,0,0,2,0x80,0);
    if(s->file==(HANDLE)(intptr_t)-1)return W16_SP_OUTOFDISK;
    s->open=1;return 1;
}
static int32_t spool_write(void *p,int32_t job,const uint8_t *data,uint32_t bytes) {
    struct spool_file *s=p;DWORD done=0;(void)job;
    if(!s->open)return W16_SP_ERROR;
    if(!WriteFile(s->file,data,bytes,&done,0) || done!=bytes){s->failed=1;return W16_SP_OUTOFDISK;}
    return (int32_t)bytes;
}
static int32_t spool_page(void *p,int32_t job,int start){(void)p;(void)job;(void)start;return 1;}
static int32_t spool_finish(void *p,int32_t job,int remove) {
    struct spool_file *s=p;(void)job;
    if(!s->open)return W16_SP_ERROR;
    int ok=FlushFileBuffers(s->file);if(!CloseHandle(s->file))ok=0;s->open=0;
    if(remove || !ok || s->failed){DeleteFileA(s->path);return remove?1:W16_SP_ERROR;}
    s->committed=1;return 1;
}
static const struct w16_spool_ops spool_file_ops={spool_open,spool_write,spool_page,spool_finish};
/* One quoted or blank-separated argument of the tail. */
static const char *argument(const char *at,char *out,unsigned capacity) {
    while(*at==' ' || *at=='\t')at++;
    unsigned n=0;int quoted=*at=='"';if(quoted)at++;
    while(*at && (quoted?*at!='"':*at!=' ' && *at!='\t')){if(n+1>=capacity)return 0;out[n++]=*at++;}
    if(quoted){if(*at!='"')return 0;at++;}
    out[n]=0;return n?at:0;
}
static int same_option(const char *a,const char *b) {
    while(*a && *b && (*a|32)==(*b|32)){a++;b++;}
    return !*a && !*b;
}
/* The whole of a file up to `limit` bytes (VirtualAlloc'd), or 0. */
static uint8_t *read_whole(const char *path,uint32_t limit,uint32_t *size) {
    HANDLE file=CreateFileA(path,0x80000000u,1,0,3,0,0);
    if(file==(HANDLE)(intptr_t)-1)return 0;
    DWORD high=0,bytes=GetFileSize(file,&high),done=0;
    if(high || !bytes || bytes>limit){CloseHandle(file);return 0;}
    uint8_t *data=VirtualAlloc(0,bytes,0x3000,4);
    int ok=data && ReadFile(file,data,bytes,&done,0) && done==bytes;CloseHandle(file);
    if(!ok){if(data)VirtualFree(data,0,0x8000);return 0;}
    *size=bytes;return data;
}
/* fx-pointprint c29: options after the title: /DEVMODE "<file>" (the job's Windows 3.1 DEVMODE, its public fields merged
 * by the driver's ExtDeviceMode before Enable), /POSTSCRIPT (render only for a PostScript driver, GETTECHNOLOGY: Windows
 * 98 spools PostScript printers' output as RAW PostScript produced while the application prints, Resource Kit ch. 11; a
 * driver that is not PostScript ends with W16PRN_E_NOT_POSTSCRIPT, exit code 3, and no output). GDI's raster fonts come
 * from the CiukiOS faces in /system/fonts (sans, serif, fixed pitch); a missing face leaves that family to the others. */
/* fx-pointprint c31: the printer data of GDI.281/282 (prndata.c) for the device this host serves: /DEFAULTDEVMODE is the
 * printer's stored default DEVMODE (what Windows 98 keeps as the printer's "Default DevMode"), the model is the device name.
 * fx-pointprint c32 (decision 2): /PRINTERDATA "<file>" is the printer's stored PrinterDriverData (the W16PD1 record the
 * spooler keeps per printer, apps/libprint cp_prndata_get); a damaged record is not used (the driver starts without its
 * settings, as with an absent key). When the driver changed its values the store is written back to "<file>.new"; when it
 * set the default DEVMODE and the printer had none, that DEVMODE goes to "<file>.ddm" (Windows 98 keeps both in the
 * printer's registry key as the driver writes them). The spooler validates and stores them (w16render.c). */
static struct w16_printer_data *printer_data_new(struct native_host *n,const char *device,const char *default_path,const char *data_path) {
    struct w16_printer_data *d=VirtualAlloc(0,sizeof(*d),0x3000,4);if(!d)return 0;
    w16_pd_init(d,device,device);
    uint32_t bytes=0;uint8_t *dm=default_path && default_path[0]?read_whole(default_path,W16_PD_DEVMODE_MAX,&bytes):0;
    if(dm){(void)w16_pd_set_devmode(d,dm,bytes);VirtualFree(dm,0,0x8000);}
    uint8_t *values=data_path && data_path[0]?read_whole(data_path,W16_PD_FILE_MAX,&bytes):0;
    if(values){(void)w16_pd_load(d,values,bytes);VirtualFree(values,0,0x8000);}
    d->changed=0;d->devmode_changed=0;
    n->host.printer_data=d;return d;
}
static int write_whole(const char *path,const uint8_t *data,uint32_t bytes) {
    HANDLE file=CreateFileA(path,0x40000000u,0,0,2,0x80,0);DWORD done=0;
    if(file==(HANDLE)(intptr_t)-1)return 0;
    int ok=WriteFile(file,data,bytes,&done,0) && done==bytes && FlushFileBuffers(file);
    if(!CloseHandle(file))ok=0;
    if(!ok)DeleteFileA(path);
    return ok;
}
/* c32: what the driver changed, for the spooler to keep: <data>.new (the values), <data>.ddm (a first default DEVMODE). */
static void printer_data_commit(const struct w16_printer_data *d,const char *data_path,int had_default) {
    char path[272];unsigned n=0;
    if(!d || !data_path || !data_path[0])return;
    while(data_path[n] && n+5<sizeof(path)){path[n]=data_path[n];n++;}
    if(data_path[n])return;
    if(d->changed) {
        uint8_t *out=VirtualAlloc(0,W16_PD_FILE_MAX,0x3000,4);uint32_t bytes=0;
        w16_copy(path+n,".new",5);
        if(out && !w16_pd_save(d,out,W16_PD_FILE_MAX,&bytes))(void)write_whole(path,out,bytes);
        if(out)VirtualFree(out,0,0x8000);
    }
    if(d->devmode_changed && !had_default && d->devmode_bytes){w16_copy(path+n,".ddm",5);(void)write_whole(path,d->devmode,d->devmode_bytes);}
}
static void printer_data_free(struct native_host *n,struct w16_printer_data *d){n->host.printer_data=0;if(d)VirtualFree(d,0,0x8000);}
static uint32_t print_driver(struct native_host *n,const char *driver,const char *tail) {
    static char input[260],output[260],device[128],port[128],title[128],option[260],devmode_path[260],default_path[260],data_path[260];static struct w16prn printer;
    const char *at=tail;
    if(!(at=argument(at,input,sizeof input)) || !(at=argument(at,output,sizeof output)) ||
       !(at=argument(at,device,sizeof device)) || !(at=argument(at,port,sizeof port)))return 87;
    const char *rest=argument(at,title,sizeof title);if(!rest)title[0]=0;
    int postscript=0;devmode_path[0]=0;default_path[0]=0;data_path[0]=0;
    while(rest && (rest=argument(rest,option,sizeof option))) {
        if(same_option(option,"/POSTSCRIPT"))postscript=1;
        else if(same_option(option,"/DEVMODE")){if(!(rest=argument(rest,devmode_path,sizeof devmode_path)))return 87;}
        else if(same_option(option,"/DEFAULTDEVMODE")){if(!(rest=argument(rest,default_path,sizeof default_path)))return 87;}
        else if(same_option(option,"/PRINTERDATA")){if(!(rest=argument(rest,data_path,sizeof data_path)))return 87;}   /* c32 */
        else return 87;
    }
    uint32_t size=0,devmode_bytes=0;uint8_t *emf=read_whole(input,16u*1024u*1024u,&size),*devmode=0;
    if(!emf || size<88){if(emf)VirtualFree(emf,0,0x8000);return 13;}
    if(devmode_path[0] && !(devmode=read_whole(devmode_path,0x2000u,&devmode_bytes))){VirtualFree(emf,0,0x8000);return 13;}
    static const char *const face_files[W16PRN_FACES]={"/system/fonts/CIUKIOS.CFN","/system/fonts/NOTOSERF.CFN","/system/fonts/INCONSOL.CFN"};
    struct w16prn_face faces[W16PRN_FACES];
    for(unsigned k=0;k<W16PRN_FACES;k++){faces[k].size=0;faces[k].bytes=read_whole(face_files[k],65536u,&faces[k].size);}
    struct spool_file spool={.path=output};
    n->host.spool=&spool_file_ops;n->host.spool_cookie=&spool;
    struct w16_printer_data *data=printer_data_new(n,device,default_path,data_path);
    unsigned task;uint32_t error=data?w16_host_service_task(&n->host,16384,&task):8;
    if(!error) {
        error=w16prn_open_ex(&printer,&n->host,task,driver,device,port,devmode,devmode_bytes);
        if(!error) {
            w16prn_set_faces(&printer,faces);
            if(postscript && !w16prn_is_postscript(&printer))error=W16PRN_E_NOT_POSTSCRIPT;
            else error=w16prn_print_emf(&printer,title,emf,size);
            uint32_t closed=w16prn_close(&printer);if(!error)error=closed;
        }
        if(!n->host.dying)w16_host_service_end(&n->host,task);
    }
    if(spool.open){CloseHandle(spool.file);DeleteFileA(output);}   /* a job the driver left open (a fault) is not delivered */
    if(!error && !spool.committed)error=W16PRN_E_ESCAPE;
    if(!n->host.dying)printer_data_commit(data,data_path,default_path[0]!=0);   /* c32: what the driver set, even for a failed job */
    n->host.spool=0;VirtualFree(emf,0,0x8000);if(devmode)VirtualFree(devmode,0,0x8000);printer_data_free(n,data);
    for(unsigned k=0;k<W16PRN_FACES;k++)if(faces[k].bytes)VirtualFree((void *)faces[k].bytes,0,0x8000);
    host_record(driver,error==W16PRN_E_NOT_POSTSCRIPT?"win16-print-driver-not-postscript":error?"win16-print-driver-failed":
                "win16-print-driver-done",error,0);
    return error;
}
/* fx-pointprint c30: the printer's Setup, as the Windows 98 Printers folder offers it for a printer with a Windows 3.x driver
 * (the driver's own dialog through ExtDeviceMode with DM_PROMPT, prndrv.c w16prn_setup). The Printers program
 * (apps/libprint/w16render.c cp_setup_start) starts the installed driver as this host's image with
 *   /PRINTERSETUP "<stored DEVMODE file, or ->" "<new DEVMODE file>" "<device name>" "<port>" [/PRINTERDATA "<file>"]
 * Exit 0: OK, the new DEVMODE is in the output file (empty for a Windows 3.0 driver that keeps its own settings); 2: the user
 * cancelled, nothing written; 1: failure (the error is in the host record "win16-printer-setup-failed"). */
static uint32_t printer_setup(struct native_host *n,const char *driver,const char *tail,int *cancelled) {
    static char input[260],output[260],device[128],port[128],option[32],data_path[260];static struct w16prn printer;static uint8_t result[0x2000];
    const char *at=tail;*cancelled=0;data_path[0]=0;
    if(!(at=argument(at,input,sizeof input)) || !(at=argument(at,output,sizeof output)) ||
       !(at=argument(at,device,sizeof device)) || !(at=argument(at,port,sizeof port)))return 87;
    while(*at==' ' || *at=='\t')at++;
    /* c32: [/PRINTERDATA "<file>"], the printer's stored PrinterDriverData (a driver's setup dialog changes them too) */
    if(*at){if(!(at=argument(at,option,sizeof option)) || !same_option(option,"/PRINTERDATA") || !(at=argument(at,data_path,sizeof data_path)))return 87;}
    while(*at==' ' || *at=='\t')at++;
    if(*at)return 87;
    uint32_t stored_bytes=0;uint8_t *stored=0;
    if(!(input[0]=='-' && !input[1]) && !(stored=read_whole(input,0x2000u,&stored_bytes)))return 13;
    struct w16_printer_data *data=printer_data_new(n,device,input[0]=='-' && !input[1]?0:input,data_path);   /* c31, c32 */
    unsigned task;uint32_t error=data?w16_host_service_task(&n->host,16384,&task):8,bytes=0;int accepted=0;
    if(!error) {
        error=w16prn_load(&printer,&n->host,task,driver,device,port);
        if(!error){
            error=w16prn_setup(&printer,0,stored,stored_bytes,result,sizeof(result),&bytes,&accepted);
            w16prn_unload(&printer);
        }
        if(!n->host.dying)w16_host_service_end(&n->host,task);
    }
    if(stored)VirtualFree(stored,0,0x8000);
    if(!n->host.dying)printer_data_commit(data,data_path,1);            /* c32: the default DEVMODE is the dialog's result */
    printer_data_free(n,data);
    if(!error && accepted){
        HANDLE file=CreateFileA(output,0x40000000u,0,0,2,0x80,0);DWORD done=0;
        if(file==(HANDLE)(intptr_t)-1)error=82;
        else{
            int ok=(!bytes || (WriteFile(file,result,bytes,&done,0) && done==bytes)) && FlushFileBuffers(file);
            if(!CloseHandle(file))ok=0;
            if(!ok){DeleteFileA(output);error=29;}
        }
    }
    if(!error && !accepted)*cancelled=1;
    host_record(driver,error?"win16-printer-setup-failed":accepted?"win16-printer-setup-done":"win16-printer-setup-cancelled",error,0);
    return error;
}
void W32API entry(void) {
    /* The program and its tail come first: the IS5 decision needs them
     * whatever the host's own state (fx-is5win16b). */
    struct w32_process_parameters *parameters=NtCurrentTeb()->ProcessEnvironmentBlock->ProcessParameters;
    char path[W16_MODULE_PATH],command[512],resolved[W16_MODULE_PATH];
    if(!ansi(&parameters->ImagePathName,path,sizeof(path)) || !ansi(&parameters->CommandLine,command,sizeof(command))) {
        host_record("win16host.exe","win16-parameters",87,0);ExitProcess(87);
    }
    const char *tail=command;
    if(*tail=='"'){tail++;while(*tail && *tail!='"')tail++;if(*tail)tail++;}
    else while(*tail && *tail!=' ' && *tail!='\t')tail++;
    while(*tail==' ' || *tail=='\t')tail++;
    int is5=is5_image(path);
    struct native_host *n=HeapAlloc(GetProcessHeap(),8,sizeof(*n));if(!n)host_stop(is5,path,tail,"win16-host-init",8);
    n->gate.gate=gate;n->tail=tail;n->is5=is5;
    crash_state.path=path;crash_state.tail=tail;crash_state.is5=is5;crash_state.host=n;
    SetUnhandledExceptionFilter(host_exception);
    struct w16_host_ops ops={.tid=tid,.wait=wait_word,.wake=wake_word,.pause=pause_cpu,.resolve=resolve,.probe=probe,
        .worker=worker,.queue_count=queue_count,.launch_pe=launch_pe,.fault=fault,.diagnostic=ui_diagnostic,.dos=dos,.trace=trace,.demand=demand,
        .nudge=nudge,.ack_nudge=ack_nudge,.reap=reap,
        .load32=load32,.free32=free32,.proc32=proc32,.call32=call32,.call_sl=call_sl};
    uint32_t error=w16_host_init(&n->host,&ops,n,&memory,n,&w16_ldt_real_ops,&n->gate,&w16_run_real_ops,&n->gate,open_image,n);
    if(error){fault(n,0,"win16-host-authority-or-initialization");host_stop(is5,path,tail,"win16-host-init",error);}
    active=n;
    uintptr_t provider=resolve(n,"kernel32.dll","CiukiSetWin16ThunkProvider");
    if(provider)((void (W32API *)(const struct ciuki_win16_thunk_provider *))provider)(&thunk_provider);
    uintptr_t hook=resolve(n,"user32.dll","CiukiUserSetWaitHooks");
    if(!hook || !w16ui_bind_controls(&n->host.ui))host_stop(is5,path,tail,"win16-host-bind",127);
    ((void (W32API *)(const struct u32_wait_hooks *))hook)(&hooks);
    w16_copy(n->application,path,sizeof(path));
    /* fx-pointprint c28: the spooler's printer-driver mode (print_driver above). */
    {
        static const char mode[]="/PRINTDRIVER ";unsigned k=0;
        while(mode[k] && (tail[k]==mode[k] || (mode[k]>='A' && mode[k]<='Z' && tail[k]==mode[k]+32)))k++;
        if(!mode[k]) {
            uint32_t printed=print_driver(n,path,tail+k);
            ((void (W32API *)(const struct u32_wait_hooks *))hook)(0);active=0;
            (void)w16_host_destroy(&n->host,printed!=0);
            ExitProcess(printed==W16PRN_E_NOT_POSTSCRIPT?3u:printed?1u:0u);   /* the detail is in the host record */
        }
    }
    /* fx-pointprint c30: the printer's Setup (printer_setup above). */
    {
        static const char mode[]="/PRINTERSETUP ";unsigned k=0;
        while(mode[k] && (tail[k]==mode[k] || (mode[k]>='A' && mode[k]<='Z' && tail[k]==mode[k]+32)))k++;
        if(!mode[k]) {
            int cancelled=0;uint32_t done=printer_setup(n,path,tail+k,&cancelled);
            ((void (W32API *)(const struct u32_wait_hooks *))hook)(0);active=0;
            (void)w16_host_destroy(&n->host,done!=0);
            ExitProcess(done?1u:cancelled?2u:0u);
        }
    }
    const uint8_t *bytes;uint32_t size;error=open_image(n,path,&bytes,&size,resolved,sizeof(resolved));
    if(error)host_stop(is5,path,tail,"win16-open-error",error);
    if(is5)is5_check(n,path,bytes,size,tail);
    char *environment=GetEnvironmentStringsA();unsigned task;
    error=w16_host_task(&n->host,bytes,size,path,tail,environment,(uint16_t)parameters->ShowWindowFlags,&task);
    if(environment)FreeEnvironmentStringsA(environment);
    /* A stub the Win16 loader refuses (no code, a refused segment) also
     * keeps the bootstrap path, named by the loader's error. */
    if(error)host_stop(is5,path,tail,"win16-load-error",error);
    uint32_t workers;
    while((workers=__atomic_load_n(&n->worker_count,__ATOMIC_ACQUIRE)))wait_word(n,&n->worker_count,workers);
    for(unsigned i=0;i<W16_TASKS_MAX;i++)reap(n,i);
    uint32_t result=n->primary_exit;
    /* fx-wormsw16: an IS5 stub that ended without starting its 32-bit
     * engine is recorded with its exit code (its own dialog, a cancel, or
     * a failure inside the stub); the bootstrap is not started, the stub
     * has already run. */
    if(is5 && !__atomic_load_n(&n->launches,__ATOMIC_ACQUIRE))host_record(path,"win16-stub-exit",result,1);
    ((void (W32API *)(const struct u32_wait_hooks *))hook)(0);active=0;
    if(!w16_host_destroy(&n->host,0)){host_record(path,"win16-destroy",487,is5);ExitProcess(487);}
    for(unsigned i=0;i<n->file_count;i++)VirtualFree((void *)n->files[i].bytes,0,0x8000);
    HeapFree(GetProcessHeap(),0,n);ExitProcess(result);
}
