/* Independent tiny instruction oracle for the production RUN dispatcher.
 * Only the fixture executes this decoder; production uses the kernel gate.
 * SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../../sdk/win16/host/host.h"
struct fixture {struct w16_mock mock;uint32_t tid,calls,trace,waits,faults;
    const uint8_t *dll,*dep;uint32_t dll_bytes,dep_bytes;uint16_t dll_cs,dep_cs;uint16_t wep_order[128];unsigned lib_entries,weps,dos_closes;struct w16_host *host;unsigned task,native_calls;uint32_t expected_error;uint32_t nested;
    uint16_t saved_selector;unsigned free_fails,path_tried;char launched[512];uint16_t launched_show;
    /* fx-win16beta round 2: the TOOLHELP notification callbacks the oracle entered (code selector th_cs, entries 0, 8,
     * 24 and 80), with the record dwData pointed at; th_nest patches entry 80 at its second call. */
    uint16_t th_cs;unsigned th_count,th_nest;uint8_t *th_code;
    struct {uint16_t id,who,current;uint32_t data;uint8_t record[20];char name[12];} th_seen[64];
    const char *fault_name;uint32_t fault_esp;
    /* review r1 (fx-win16beta): TerminateApp's UAE box (MessageBoxA calls, the last caption and flags); MessageBeep
     * running f->nested as a probe (its answer kept, not asserted); cycle 2's registrations in FIXDLL's code. */
    unsigned boxes,box_flags;char box_caption[24];int beep_probe,beep_ok,th_dll;};
static void *alloc(uint32_t n){return calloc(1,n);}
static uint32_t tid(void *p){return ((struct fixture *)p)->tid;}
static void wait_word(void *p,volatile uint32_t *v,uint32_t expected){(void)v;(void)expected;((struct fixture *)p)->waits++;}
static void wake_word(void *p,volatile uint32_t *v){(void)p;(void)v;}
static void pause_cpu(void *p){(void)p;}
static struct fixture *active_fixture;
static uint32_t load32(void *p,const char *path,uint32_t file,uint32_t flags){
    struct fixture *f=p;assert(!strcmp(path,"NATIVE.DLL") && !file && !flags && !f->host->token);return 0x10000000;
}
static uint32_t free32(void *p,uint32_t module){struct fixture *f=p;assert((module==0x10000000 || module==0x20000000) && !f->host->token);if(f->free_fails){f->free_fails=0;return 0;}return 1;}
static uint32_t proc32(void *p,uint32_t module,const char *name,uint32_t ordinal){(void)p;assert((module==0x10000000 || module==0x20000000) && !name && ordinal==1);return 0x12345678;}
static uint32_t call32(void *p,uint32_t target,const uint32_t *args,unsigned count,int cdecl){
    (void)args;struct fixture *f=p;struct w16_host *h=f->host;
    assert(target==0x12345678 && !count && !cdecl && !h->token && h->state[f->task].native_depth);
    /* #2: a second Win16 task can run while this native body waits. */
    unsigned other=(f->task+1)%W16_TASKS_MAX;uint32_t tid_saved=f->tid;
    assert(!(h->tasks[other].flags&W16_TASK_LIVE));
    h->tasks[other].flags=W16_TASK_LIVE;h->tasks[other].handle=0x4321;h->state[other].tid=++f->tid;
    assert(w16_host_enter(h,other) && h->binding.current==&h->tasks[other]);w16_host_leave(h);
    h->tasks[other].flags=0;h->state[other].tid=0;f->tid=tid_saved;
    /* Reentry reacquires the original task, then leaves it unlocked again. */
    uint32_t seg=w16_far(h->tasks[f->task].dgroup,0);
    assert(w16_host_map_sl(h,seg) && !h->token);
    return 0x87654321;
}
static uint32_t call_sl(void *p,uint32_t target,uint32_t frame,uint32_t *edx,uint32_t *ecx){
    struct fixture *f=p;assert(target==0x12345678 && frame && !f->host->token);*edx=0;*ecx=0;return 0xbeef;
}
static int W32API to_ascii(unsigned vk,unsigned scan,const uint8_t *keys,uint16_t *out,unsigned flags){
    (void)keys;assert(vk==65 && scan==30 && !flags);*out=0x41;return 1;
}
static int W32API beep(unsigned type) {
    (void)type;struct fixture *f=active_fixture;f->native_calls++;
    struct w16_callback_frame cb={.target=f->nested,.returns=W16_RET_WORD};uint32_t out;
    if(f->beep_probe){f->beep_ok=w16_host_callback(f->host,&f->host->tasks[f->task],&cb,&out);return 1;}
    assert(!w16_host_callback(f->host,&f->host->tasks[f->task],&cb,&out));return 1;
}
static int W32API message_box(void *window,const char *text,const char *caption,unsigned flags) {
    struct fixture *f=active_fixture;assert(!window && text && caption && !f->host->token);
    assert(!strcmp(text,"This program has performed an illegal operation and will be shut down.\n\nIf the problem persists, contact the program vendor."));
    f->boxes++;f->box_flags=flags;snprintf(f->box_caption,sizeof(f->box_caption),"%s",caption);return 1;
}
/* fx-win16beta round 2: USER32 GetFreeSystemResources (CiukiOS user32 resources.c) and KERNEL32 GlobalMemoryStatus
 * for TOOLHELP SystemHeapInfo/MemManInfo. */
static unsigned W32API free_resources(unsigned kind){return kind==2?77u:kind==1?66u:0u;}
static void W32API memory_status(uint32_t *m){m[1]=50;m[2]=64u<<20;m[3]=32u<<20;m[4]=128u<<20;m[5]=96u<<20;m[6]=256u<<20;m[7]=200u<<20;}
static uintptr_t resolve(void *p,const char *m,const char *n){(void)m;active_fixture=p;if(!strcmp(n,"ToAscii"))return (uintptr_t)to_ascii;
    if(!strcmp(n,"GetFreeSystemResources"))return (uintptr_t)free_resources;
    if(!strcmp(n,"GlobalMemoryStatus"))return (uintptr_t)memory_status;
    if(!strcmp(n,"MessageBoxA"))return (uintptr_t)message_box;
    return !strcmp(n,"MessageBeep")?(uintptr_t)beep:0;}
static int probe(void *p,uint32_t address,uint32_t bytes,int write){
    struct fixture *f=p;
    if(!w16_mock_memory_ops.pointer(&f->mock,address,bytes))return 0;
    if(write)for(uint32_t n=0;n<bytes;n++)if(f->mock.committed[(address+n-0x10000)/4096]!=1)return 0;
    return 1;
}
static void fault(void *p,const struct ciuki_w32_win16_args *r,const char *name){
    struct fixture *f=p;f->fault_name=name;f->fault_esp=r?r->esp:0;
    if(strcmp(name,"int80-from-16bit"))fprintf(stderr,"fault %s\n",name);f->faults++;}
static void trace(void *p,const char *m,unsigned o,const char *n){(void)m;(void)o;(void)n;((struct fixture *)p)->trace++;}
/* fx-installcompat: a Win32 image the 16-bit search finds in another
 * directory than the typed name says (an IS5/IS3 engine started by WinExec). */
static const uint8_t pe_child[68]={'M','Z',[60]=64,[64]='P','E'};
static uint32_t launch_pe(void *p,const char *command,uint16_t show){
    struct fixture *f=p;assert(strlen(command)<sizeof(f->launched));strcpy(f->launched,command);f->launched_show=show;return 33;
}
static uint32_t open_dll(void *p,const char *name,const uint8_t **bytes,uint32_t *size,char *path,uint32_t capacity) {
    struct fixture *f=p;
    if(!strcmp(name,"C:\\Program Files\\App\\PATHDL.DLL")){f->path_tried++;return 126;}
    /* fx-dosfromwin: an MS-DOS program (MZ without a new header) and a
     * batch file the 16-bit search finds. */
    if(!strcmp(name,"dosprog.EXE")) {
        static const uint8_t dos_child[64]={'M','Z'};static const char found[]="C:\\GAMES\\DOSPROG.EXE";
        *bytes=dos_child;*size=sizeof(dos_child);memcpy(path,found,sizeof(found));return 0;
    }
    if(!strcmp(name,"setup.bat")) {
        static const uint8_t batch[]="@ECHO OFF\r\n";static const char found[]="C:\\GAMES\\SETUP.BAT";
        *bytes=batch;*size=sizeof(batch)-1;memcpy(path,found,sizeof(found));return 0;
    }
    if(!strcmp(name,"pechild.EXE")) {
        static const char found[]="C:\\Game Setup\\PECHILD.EXE";assert(capacity>=sizeof(found));
        *bytes=pe_child;*size=sizeof(pe_child);memcpy(path,found,sizeof(found));return 0;
    }
    assert(capacity>10);int dep=strstr(name,"DEPDLL")!=0;assert(dep || strstr(name,"FIXDLL"));
    *bytes=dep?f->dep:f->dll;*size=dep?f->dep_bytes:f->dll_bytes;memcpy(path,dep?"DEPDLL.DLL":"FIXDLL.DLL",11);return 0;
}
static uint8_t *address(struct fixture *f,uint16_t sel,uint32_t off,uint32_t bytes){
    uint32_t lo,hi;assert(w16_mock_lookup(&f->mock,sel,&lo,&hi));
    assert(off<=w16_desc_limit_bytes(lo,hi) && bytes-1<=w16_desc_limit_bytes(lo,hi)-off);
    uint8_t *p=w16_mock_memory_ops.pointer(&f->mock,w16_desc_base(lo,hi)+off,bytes);assert(p);return p;
}
static uint32_t dos(void *p,struct w16_task *task,struct ciuki_w32_win16_args *r) {
    struct fixture *f=p;if(!r){f->dos_closes++;return 0;}unsigned ah=(r->eax>>8)&255;r->eflags&=~1u;
    if(ah==0x3c || ah==0x3d) {
        assert(r->ds==task->dgroup && !strcmp((char *)address(f,r->ds,r->edx,9),"FILE.DAT"));r->eax=5;
    } else if(ah==0x40 || ah==0x3f) {
        assert(r->ebx==5 && r->ecx==5 && r->ds==task->dgroup);
        char *buffer=(char *)address(f,r->ds,r->edx,5);
        if(ah==0x40)assert(!memcmp(buffer,"SHARE",5));else memcpy(buffer,"SHARE",5);r->eax=5;
    } else if(ah==0x42) {assert(r->ebx==5 && !r->ecx && !r->edx);r->eax=r->edx=0;}
    else {assert(ah==0x3e && r->ebx==5);r->eax=0;}
    return 0;
}
static uint32_t get(const uint8_t *p,unsigned width){uint32_t n=0;for(unsigned i=0;i<width;i++)n|=(uint32_t)p[i]<<(8*i);return n;}
static void put(uint8_t *p,unsigned width,uint32_t n){for(unsigned i=0;i<width;i++)p[i]=(uint8_t)(n>>(8*i));}
static uint32_t *reg(struct ciuki_w32_win16_args *f,unsigned n){
    switch(n){case 0:return &f->eax;case 1:return &f->ecx;case 2:return &f->edx;case 3:return &f->ebx;
        case 4:return &f->esp;case 5:return &f->ebp;case 6:return &f->esi;default:return &f->edi;}
}
static uint32_t run(void *p,struct ciuki_w32_win16_args *r){
    struct fixture *f=p;f->calls++;
    if(f->host)for(unsigned m=0;m<W16_MODULES_MAX;m++)if(f->host->loader.modules[m].state) {
        if(!strcmp(f->host->loader.modules[m].name,"FIXDLL"))f->dll_cs=f->host->loader.modules[m].seg_selector[0];
        if(!strcmp(f->host->loader.modules[m].name,"DEPDLL"))f->dep_cs=f->host->loader.modules[m].seg_selector[0];
    }
    if(f->saved_selector) {
        uint16_t old=f->saved_selector,other;f->saved_selector=0;
        assert(f->host->selectors.pins[old>>3]);assert(!w16_sel_free(&f->host->selectors,old));
        assert(!w16_sel_alloc_array(&f->host->selectors,1,0,&other));assert(other!=old);
        assert(!w16_sel_free(&f->host->selectors,other));
    }
    if(r->cs==f->dll_cs || r->cs==f->dep_cs){if(!r->eip)f->lib_entries++;if(r->eip==32){assert(f->weps<128);f->wep_order[f->weps++]=r->cs;}}
    if(f->th_dll && f->dll_cs && r->cs==f->dll_cs && !r->eip && !f->host->notify_count) {
        /* review r1 F4: FIXDLL's LibMain registers a notification callback (FALSE, at FIXDLL:40, free bytes of its
         * 64-byte segment) and an interrupt callback in its own code, for a task handle that never ends. */
        static const uint8_t no[]={0xb8,0,0,0xca,6,0};memcpy(address(f,f->dll_cs,40,sizeof(no)),no,sizeof(no));
        struct w16_host *h=f->host;
        h->notify[0].callback=w16_far(f->dll_cs,40);h->notify[0].task=0x7777;h->notify[0].flags=0;h->notify_count=1;
        h->interrupts[1].callback=w16_far(f->dll_cs,40);h->interrupts[1].task=0x7777;h->interrupt_count=2;f->th_dll=2;
    }
    if(f->th_cs && r->cs==f->th_cs && (r->eip==0 || r->eip==8 || r->eip==24 || r->eip==80)) {
        /* BOOL CALLBACK NotifyCallback(WORD wID, DWORD dwData): SP+08h wID, SP+04h dwData, SP+00h the return */
        assert(f->th_count<64);uint8_t *frame=address(f,r->ss,r->esp&65535u,10);
        __typeof__(f->th_seen[0]) *e=&f->th_seen[f->th_count++];memset(e,0,sizeof(*e));
        e->id=(uint16_t)get(frame+8,2);e->data=get(frame+4,4);e->who=(uint16_t)r->eip;
        e->current=f->host->binding.current?(uint16_t)(f->host->binding.current-f->host->tasks):0xffffu;
        static const uint8_t sizes[14]={0,16,0,10,0,0,0,14,0,0,0,0,10,14};
        if(e->id<14 && sizes[e->id] && e->data>>16) {
            memcpy(e->record,address(f,(uint16_t)(e->data>>16),e->data&65535u,sizes[e->id]),sizes[e->id]);
            uint32_t name=e->id==1?get(e->record+12,4):0;
            for(unsigned k=0;name && k<11;k++){e->name[k]=(char)*address(f,(uint16_t)(name>>16),(name&65535u)+k,1);if(!e->name[k])break;}
        }
        if(r->eip==80 && f->th_nest && ++f->th_nest==3) {   /* the nested call: entry 80 answers FALSE from now on */
            static const uint8_t no[]={0xb8,0,0,0xca,6,0};memcpy(f->th_code+80,no,sizeof(no));
        }
    }
    for(unsigned instruction=0;instruction<1000;instruction++) {
        uint32_t lo,hi;assert(w16_mock_lookup(&f->mock,r->cs,&lo,&hi));
        unsigned width=w16_desc_big(hi)?4:2;uint8_t *code=address(f,r->cs,r->eip,1);unsigned at=1,op=code[0];
        if(op==0x66){width=6-width;op=address(f,r->cs,r->eip+at++,1)[0];}
        if(op>=0xb8 && op<=0xbf){uint32_t value=get(address(f,r->cs,r->eip+at,width),width),*v=reg(r,op-0xb8);
            *v=width==4?value:(*v&0xffff0000u)|value;r->eip+=at+width;continue;}
        if(op==0x09){assert(code[at]==0xc0);r->eflags=(r->eflags&~64u)|((r->eax&65535)?0:64);r->eip+=at+1;continue;}
        if(op==0x75){int8_t jump=(int8_t)code[at];r->eip+=at+1;if(!(r->eflags&64))r->eip=(uint16_t)(r->eip+jump);continue;}
        if(op==0x68){r->esp-=width;put(address(f,r->ss,r->esp,width),width,get(address(f,r->cs,r->eip+at,width),width));r->eip+=at+width;continue;}
        if(op==0x1e){r->esp-=width;put(address(f,r->ss,r->esp,width),width,r->ds);r->eip+=at;continue;}
        if(op==0x5d){r->ebp=get(address(f,r->ss,r->esp,width),width);r->esp+=width;r->eip+=at;continue;}
        if(op==0x83){assert(code[at]==0xc4);r->esp+=(uint32_t)(int32_t)(int8_t)address(f,r->cs,r->eip+at+1,1)[0];r->eip+=at+2;continue;}
        if(op==0xcf){uint32_t off=get(address(f,r->ss,r->esp,width),width);uint16_t sel=(uint16_t)get(address(f,r->ss,r->esp+width,width),width);
            uint32_t flags=get(address(f,r->ss,r->esp+2*width,width),width);r->esp+=3*width;r->cs=sel;r->eip=off;
            r->eflags=width==4?flags:(r->eflags&0xffff0000u)|flags;continue;}
        if(op==0x9a){uint32_t off=get(address(f,r->cs,r->eip+at,width),width);uint16_t sel=w16_get16(address(f,r->cs,r->eip+at+width,2));
            r->esp-=width;put(address(f,r->ss,r->esp,width),width,r->cs);
            r->esp-=width;put(address(f,r->ss,r->esp,width),width,r->eip+at+width+2);r->cs=sel;r->eip=off;continue;}
        if(op==0xcb || op==0xca){unsigned pop=op==0xca?w16_get16(address(f,r->cs,r->eip+at,2)):0;
            uint32_t off=get(address(f,r->ss,r->esp,width),width);uint16_t sel=(uint16_t)get(address(f,r->ss,r->esp+width,width),width);
            r->esp+=2*width+pop;r->cs=sel;r->eip=off;continue;}
        if(op==0xcd){unsigned vector=address(f,r->cs,r->eip+at,1)[0];r->event=vector==0x80?W32_W16_SYSCALL_GATE:W32_W16_EXCEPTION;
            r->vector=vector==0x80?0x80:13;r->error_code=W16_GP_ERROR_CODE(vector);return 0;}
        fprintf(stderr,"oracle unknown opcode %x ip %x\n",op,r->eip);abort();
    }
    return 87;
}
static uint32_t service(struct fixture *f,struct w16_host *h,unsigned task,const char *module,unsigned ordinal,
                         const uint16_t *words,unsigned count) {
    const struct w16_export *entry=0;
    for(unsigned m=0;m<h->builtin_count;m++)if(!strcmp(module,h->builtins[m].name))
        entry=w16_exports_find(h->builtins[m].exports,h->builtins[m].count,(uint16_t)ordinal,"",0);
    assert(entry);uint32_t target;assert(!w16_stubs_bind(&h->stubs,0,entry,&target));
    struct ciuki_w32_win16_args saved=h->state[task].frame,*r=&h->state[task].frame;
    for(unsigned n=0;n<count;n++){r->esp-=2;put(address(f,r->ss,r->esp,2),2,words[n]);}
    r->esp-=2;put(address(f,r->ss,r->esp,2),2,saved.cs);
    r->esp-=2;put(address(f,r->ss,r->esp,2),2,saved.eip);
    r->cs=(uint16_t)(target>>16);r->eip=(uint16_t)target;
    r->event=W32_W16_EXCEPTION;r->vector=13;r->error_code=W16_GP_ERROR_CODE(0xf0);
    int done;uint32_t error=w16_host_event(h,task,&done);
    if(f->expected_error){assert(error==f->expected_error);f->expected_error=0;return error;}
    assert(!error && !done);
    assert(r->cs==saved.cs && r->eip==saved.eip && r->esp==saved.esp);
    uint32_t result=(r->eax&65535)|(r->edx&65535)<<16;*r=saved;return result;
}
static uint32_t target(struct w16_host *h,const char *module,unsigned ordinal) {
    for(unsigned m=0;m<h->builtin_count;m++)if(!strcmp(h->builtins[m].name,module)) {
        const struct w16_export *e=w16_exports_find(h->builtins[m].exports,h->builtins[m].count,(uint16_t)ordinal,"",0);
        uint32_t p;assert(e && !w16_stubs_bind(&h->stubs,(uint16_t)m,e,&p));return p;
    }
    abort();
}
static void call_code(uint8_t *code,unsigned *at,uint32_t p) {code[(*at)++]=0x9a;put(code+*at,4,p);*at+=4;}
static void review_thunks(struct fixture *f,struct w16_host *h,unsigned task) {
    uint16_t ds=h->tasks[task].dgroup;uint32_t owner=f->tid;
    memcpy(address(f,ds,512,11),"NATIVE.DLL",11);
    const uint16_t load_args[]={ds,512,0,0,0,0},proc_args[]={0x1000,0,0,1},call_args[]={0x1234,0x5678,0,0,0,0},free_args[]={0x1000,0};
    assert(service(f,h,task,"KERNEL",513,load_args,6)==0x10000000);
    assert(service(f,h,task,"KERNEL",515,proc_args,4)==0x12345678);
    assert(service(f,h,task,"KERNEL",517,call_args,6)==0x87654321);
    assert(h->token==owner && h->binding.current==&h->tasks[task] && h->recursion==1);
    f->free_fails=1;assert(!service(f,h,task,"KERNEL",514,free_args,2));
    assert(service(f,h,task,"KERNEL",517,call_args,6)==0x87654321);
    assert(service(f,h,task,"KERNEL",514,free_args,2)==1);
    for(unsigned n=0;n<W16_NATIVE_PROCS;n++)assert(!h->native_procs[n].address);
    const uint16_t external_proc[]={0x2000,0,0,1},external_free[]={0x2000,0};
    assert(service(f,h,task,"KERNEL",515,external_proc,4)==0x12345678);
    assert(service(f,h,task,"KERNEL",517,call_args,6)==0x87654321);
    assert(service(f,h,task,"KERNEL",514,external_free,2)==1);
    /* #18: synthetic real-mode BIOS objects have bounded extents. */
    const uint16_t bad_bda[]={0x40,0x1000,0},good_bda[]={0x40,0x10,0};
    assert(!service(f,h,task,"KERNEL",516,bad_bda,3));assert(service(f,h,task,"KERNEL",516,good_bda,3));
    /* #25: ToAscii writes the whole WORD, including its high byte. */
    memset(address(f,ds,512,256),0,256);put(address(f,ds,800,2),2,0xffff);
    const uint16_t key_args[]={65,30,ds,512,ds,800,0};
    assert(service(f,h,task,"KEYBOARD",4,key_args,7)==1 && get(address(f,ds,800,2),2)==0x41);
    /* #3/#4/#26: an LS connection takes its own NE reference, accepts an
     * entire DLL pathname, and refuses unrelated native threads. */
    unsigned slot;assert(!w16_ldr_find(&h->loader,"FIXDLL",&slot));
    struct w16_module *m=&h->loader.modules[slot];uint32_t uses=m->usage;
    uint8_t saved[16],*td16=address(f,m->seg_selector[0],24,16);memcpy(saved,td16,16);
    memcpy(td16,"LS01\x12\x34\x56\x78",8);put(td16+8,4,w16_far(m->seg_selector[0],48));
    uint16_t pe;assert(!w16_global_alloc(&h->globals,0,4096,0,&pe));uint32_t bytes,base;
    uint8_t *data=w16_global_pointer(&h->globals,pe,&bytes);assert(!w16_sel_get_base(&h->selectors,pe,&base));
    memcpy(data,td16,8);strcpy((char *)data+128,"Bark");
    const char *path="C:\\Program Files\\App\\FIXDLL.DLL";
    assert(w16_host_thunk_connect32(h,base,base+128,path,"NATIVE.DLL",0x10000000,1));
    assert(m->usage==uses+1 && get(data+8,4));
    assert(w16_host_thunk_connect32(h,base,base+128,path,"NATIVE.DLL",0x10000000,1) && m->usage==uses+1);
    /* Reusing the PE record must still validate the requested NE partner.
     * The production flat-thunk fixture probes a missing DLL before its
     * legitimate detach; a different loaded DLL must not alias it either. */
    uint32_t connected_table=get(data+8,4);
    const char *wrong_partners[]={"NOSUCH16.DLL","DEPDLL.DLL"};
    for(unsigned k=0;k<sizeof(wrong_partners)/sizeof(wrong_partners[0]);k++) {
        assert(!w16_host_thunk_connect32(h,base,base+128,wrong_partners[k],"NATIVE.DLL",0x10000000,1));
        assert(!w16_host_thunk_connect32(h,base,base+128,wrong_partners[k],"NATIVE.DLL",0x10000000,0));
        assert(m->usage==uses+1 && get(data+8,4)==connected_table);
    }
    f->tid=owner+1;uint32_t table=get(data+8,4);
    assert(!w16_host_thunk_connect32(h,base,base+128,path,"NATIVE.DLL",0x10000000,0));
    assert(m->usage==uses+1 && get(data+8,4)==table);f->tid=owner;
    assert(w16_host_thunk_connect32(h,base,base+128,path,"NATIVE.DLL",0x10000000,0));
    assert(m->usage==uses && !get(data+8,4));
    data[4]^=1;assert(!w16_host_thunk_connect32(h,base,base+128,path,"NATIVE.DLL",0x10000000,1) && m->usage==uses);data[4]^=1;
    assert(!w16_host_thunk_connect32(h,base,base+128,"C:\\Program Files\\App\\PATHDL.DLL","NATIVE.DLL",0x10000000,1) && f->path_tried==1);
    /* fx-win16beta: USER.OpenDriver's module (w16_host_driver_load): LoadLibrary16 on the calling task and its
     * DRIVERPROC; the driver list, not the task, owns the use, and CloseDriver's w16_host_driver_free releases it. A
     * builtin has no DRIVERPROC; a thread without the Win16 lock gets no module. */
    {
        uint16_t module=0;uint32_t proc=0,task_uses=h->state[task].library_uses[slot];
        assert(!w16_host_driver_load(h,"FIXDLL.DLL",&module,&proc) && module==m->handle && proc && m->usage==uses+1);
        assert(h->state[task].library_uses[slot]==task_uses);
        uint32_t bark=0;assert(!w16_ldr_entry(&h->loader,slot,1,&bark) && bark==proc);
        assert(!w16_host_driver_free(h,module) && m->usage==uses && w16_host_driver_free(h,0x4444)==6);
        assert(w16_host_driver_load(h,"KERNEL",&module,&proc)==127);
        assert(w16_host_driver_load(h,"C:\\Program Files\\App\\PATHDL.DLL",&module,&proc)==2 && f->path_tried==2);
        f->tid=owner+1;assert(w16_host_driver_load(h,"FIXDLL.DLL",&module,&proc)==5 && m->usage==uses);f->tid=owner;
    }
    /* The bare SL form succeeds only for a registered table. */
    put(data+256,4,0x12345678);h->flat[0].used=1;h->flat[0].targets=base+256;
    struct ciuki_w32_win16_args saved_frame=h->state[task].frame;h->state[task].frame.edx=base+256;h->state[task].frame.ecx=0;
    assert(service(f,h,task,"KERNEL",630,0,0)==0xbeef);h->state[task].frame=saved_frame;
    h->flat[0].used=0;h->flat[0].targets=0;
    memcpy(td16,saved,16);assert(!w16_global_free(&h->globals,pe));
}
static struct ciuki_w32_win16_args dpmi_call(struct w16_host *h,unsigned task,uint16_t code,unsigned function,uint16_t selector,uint32_t value) {
    struct ciuki_w32_win16_args saved=h->state[task].frame,*r=&h->state[task].frame;
    r->cs=code;r->eip=0;r->eax=function;r->ebx=selector;r->ecx=value>>16;r->edx=value&65535;
    if(function==9)r->ecx=value;
    r->es=saved.ds;r->edi=900;
    r->event=W32_W16_EXCEPTION;r->vector=13;r->error_code=W16_GP_ERROR_CODE(0x31);
    int done;assert(!w16_host_event(h,task,&done) && !done);
    struct ciuki_w32_win16_args result=*r;*r=saved;return result;
}
static void review_descriptors(struct fixture *f,struct w16_host *h,unsigned task) {
    uint16_t code;assert(!w16_global_alloc_code(&h->globals,0,16,0,&code));
    uint32_t bytes,base;uint8_t *p=w16_global_pointer(&h->globals,code,&bytes);p[0]=0xcd;p[1]=0x31;
    assert(!w16_sel_get_base(&h->selectors,h->tasks[task].dgroup,&base));
    const unsigned order[6][3]={{9,8,7},{9,7,8},{8,9,7},{8,7,9},{7,9,8},{7,8,9}};
    for(unsigned i=0;i<6;i++) {
        uint16_t selector;assert(!w16_sel_alloc_array(&h->selectors,1,0,&selector));
        for(unsigned n=0;n<3;n++) {
            unsigned fn=order[i][n];struct ciuki_w32_win16_args r=dpmi_call(h,task,code,fn,selector,fn==7?base:fn==8?~0u:0xc0f2);
            assert(!(r.eflags&1));
        }
        uint32_t lo,hi;assert(!w16_sel_descriptor(&h->selectors,selector,&lo,&hi));
        assert(w16_desc_present(hi) && w16_desc_base(lo,hi)==base && !h->deferred[selector>>3].used);
        if(w16_desc_limit_bytes(lo,hi)!=((CIUKI_W32_APP_LIMIT-base)&~0xfffu)-1u)
            fprintf(stderr,"descriptor order=%u base=%x limit=%x expected=%x\n",i,base,w16_desc_limit_bytes(lo,hi),((CIUKI_W32_APP_LIMIT-base)&~0xfffu)-1u);
        assert(w16_desc_limit_bytes(lo,hi)==((CIUKI_W32_APP_LIMIT-base)&~0xfffu)-1u);
        assert(!w16_sel_free(&h->selectors,selector));
    }
    uint16_t selector;assert(!w16_sel_alloc_array(&h->selectors,1,0,&selector));
    struct ciuki_w32_win16_args r=dpmi_call(h,task,code,9,selector,0xf2);assert(!(r.eflags&1) && h->deferred[selector>>3].used);
    /* #17: a selector outside the LDT cannot alias a deferred slot. */
    r=dpmi_call(h,task,code,6,(uint16_t)(selector+W16_LDT_CAPACITY*8),0);assert(r.eflags&1);
    uint32_t descriptor[2];assert(!w16_sel_descriptor(&h->selectors,h->tasks[task].dgroup,descriptor,descriptor+1));
    memcpy(address(f,h->tasks[task].dgroup,900,8),descriptor,8);
    r=dpmi_call(h,task,code,12,selector,0);assert(!(r.eflags&1) && !h->deferred[selector>>3].used);
    r=dpmi_call(h,task,code,6,selector,0);assert(!(r.eflags&1) && (((r.ecx&65535)<<16)|(r.edx&65535))==base);
    r=dpmi_call(h,task,code,8,selector,255);assert(!(r.eflags&1));
    uint32_t actual;assert(!w16_sel_get_base(&h->selectors,selector,&actual) && actual==base);
    assert(!w16_sel_free(&h->selectors,selector));assert(!w16_global_free(&h->globals,code));
}
static void review(struct fixture *f,struct w16_host *h,unsigned task) {
    f->host=h;f->task=task;active_fixture=f;
    struct w16_host_state *s=&h->state[task];struct ciuki_w32_win16_args saved=s->frame;
    uint16_t handle;assert(!w16_global_alloc_code(&h->globals,0,256,0,&handle));
    uint32_t size;uint8_t *code=w16_global_pointer(&h->globals,handle,&size);
    for(unsigned nested=0;nested<2;nested++) {
        unsigned at=0;code[at++]=0x1e;code[at++]=0x68;put(code+at,2,700);at+=2;call_code(code,&at,target(h,"KERNEL",55));
        code[at++]=0x09;code[at++]=0xc0;code[at++]=0x75;unsigned branch=at++;
        if(nested){code[at++]=0x68;put(code+at,2,0);at+=2;call_code(code,&at,target(h,"USER",104));}
        else {code[at++]=0x1e;code[at++]=0x68;put(code+at,2,700);at+=2;
            code[at++]=0x68;put(code+at,2,3);at+=2;call_code(code,&at,target(h,"KERNEL",56));}
        code[branch]=(uint8_t)(at-branch-1);call_code(code,&at,target(h,"KERNEL",3));code[at++]=0xcb;
        at=128;code[at++]=0x1e;code[at++]=0x68;put(code+at,2,700);at+=2;
        code[at++]=0x68;put(code+at,2,3);at+=2;call_code(code,&at,target(h,"KERNEL",56));
        f->nested=w16_far(handle,128);
        struct w16_callback_frame cb={.target=w16_far(handle,0),.returns=W16_RET_LONG};uint32_t result,trace_before=f->trace;
        assert(w16_host_callback(h,&h->tasks[task],&cb,&result));assert(result==W16_VERSION_GETVERSION);
        assert(f->trace-trace_before==(nested?4u:3u));assert(!s->escaped && !h->tasks[task].depth);
        assert(!memcmp(&s->frame,&saved,sizeof(saved)));
    }
    assert(f->native_calls==1);
    /* A saved selector not used by the nested frame is still reserved. */
    uint16_t outer;assert(!w16_sel_alias(&h->selectors,handle,true,&outer));
    f->saved_selector=outer;s->frame.cs=outer;
    struct w16_callback_frame cb={.target=w16_far(handle,0),.returns=W16_RET_LONG};uint32_t result;
    /* FS is removed from the running nested frame by its RUN test hook only
     * after the saved-frame pin has been established. */
    assert(w16_host_callback(h,&h->tasks[task],&cb,&result));s->frame=saved;
    assert(!h->selectors.pins[outer>>3]);assert(!w16_sel_entry(&h->selectors,outer));
    /* Direct interrupt handlers remain callable when INT 21h is hooked. */
    code[224]=0xcd;code[225]=0x21;s->frame.cs=handle;s->frame.eip=224;s->frame.eax=0x3521;
    s->frame.event=W32_W16_EXCEPTION;s->frame.vector=13;s->frame.error_code=W16_GP_ERROR_CODE(0x21);
    int done;assert(!w16_host_event(h,task,&done));uint32_t old=w16_far(s->frame.es,(uint16_t)s->frame.ebx);
    assert(old && old>>16==h->interrupt_stubs);
    s->frame=saved;s->frame.esp-=6;uint8_t *stack=address(f,s->frame.ss,s->frame.esp,6);
    put(stack,2,saved.eip);put(stack+2,2,saved.cs);put(stack+4,2,0x202);
    s->frame.cs=(uint16_t)(old>>16);s->frame.eip=(uint16_t)old;s->frame.eax=0x3000;
    s->frame.event=W32_W16_EXCEPTION;s->frame.vector=13;s->frame.error_code=W16_GP_ERROR_CODE(0xf1);
    h->protected_vectors[0x21]=w16_far(handle,224);
    assert(!w16_host_event(h,task,&done));assert((s->frame.eax&65535)==0x0a07 && s->frame.cs==saved.cs && s->frame.eip==saved.eip);
    h->protected_vectors[0x21]=0;s->frame=saved;
    for(unsigned vector=0x34;vector<=0x3d;vector++)if(vector!=0x3c) {
        code[224]=0xcd;code[225]=(uint8_t)vector;s->frame.cs=handle;s->frame.eip=224;
        s->frame.event=W32_W16_EXCEPTION;s->frame.vector=13;s->frame.error_code=W16_GP_ERROR_CODE(vector);
        assert(!w16_host_event(h,task,&done));assert(s->frame.eip==224 && code[224]==0x9b && code[225]==(vector==0x3d?0x90:0xd8+vector-0x34));
    }
    /* fx-win16beta: INT 3Ch, the segment-override form: Open Watcom's linker turned `9B <seg> D8+n` into `CD 3C b`
     * with FIxRQQ at the FWAIT and FJxRQQ one byte later; the host takes both back. Built here the way the linker
     * builds it, from the initemu.asm values, for every segment and ESC opcode. */
    {
        static const struct {uint8_t prefix;uint16_t fi,fj;} forms[4]={{0x26,0x1632,0},{0x2e,0x0e32,0xc000},{0x36,0x0632,0x8000},{0x3e,0xfe32,0x4000}};
        for(unsigned k=0;k<4;k++)for(unsigned n=0;n<8;n++) {
            uint16_t w0=(uint16_t)(0x9b|forms[k].prefix<<8)+forms[k].fi;code[224]=(uint8_t)w0;code[225]=(uint8_t)(w0>>8);
            uint16_t w1=(uint16_t)(code[225]|(0xd8+n)<<8)+forms[k].fj;code[226]=(uint8_t)(w1>>8);code[227]=0x46;
            assert(code[224]==0xcd && code[225]==0x3c);
            s->frame.cs=handle;s->frame.eip=224;s->frame.event=W32_W16_EXCEPTION;s->frame.vector=13;s->frame.error_code=W16_GP_ERROR_CODE(0x3c);
            assert(!w16_host_event(h,task,&done));
            assert(s->frame.eip==224 && code[224]==0x9b && code[225]==forms[k].prefix && code[226]==0xd8+n && code[227]==0x46);
        }
    }
    s->frame=saved;
    /* INT 31h 000Ch cannot repoint a selector owned by the global heap. */
    uint32_t desc[2];assert(!w16_sel_descriptor(&h->selectors,saved.ds,desc,desc+1));
    memcpy(address(f,saved.ds,900,8),desc,8);code[224]=0xcd;code[225]=0x31;
    uint16_t aliases[3]={saved.ds,0,0};
    assert(!w16_sel_alias(&h->selectors,aliases[0],false,&aliases[1]));
    assert(!w16_sel_alias(&h->selectors,aliases[1],false,&aliases[2]));
    for(unsigned n=0;n<3;n++) {
        s->frame.cs=handle;s->frame.eip=224;s->frame.eax=12;s->frame.ebx=aliases[n];s->frame.es=saved.ds;s->frame.edi=900;
        s->frame.event=W32_W16_EXCEPTION;s->frame.vector=13;s->frame.error_code=W16_GP_ERROR_CODE(0x31);
        assert(!w16_host_event(h,task,&done));assert(s->frame.eflags&1);s->frame=saved;
    }
    assert(!w16_sel_free(&h->selectors,aliases[2]));assert(!w16_sel_free(&h->selectors,aliases[1]));
    assert(!w16_global_free(&h->globals,handle));
    review_thunks(f,h,task);
    review_descriptors(f,h,task);
}
/* fx-is5win16: the Windows 3.1 search order of w16_search (files.c):
 * current directory, Windows, system, the task's directory, PATH; ".DLL"
 * appended to a name without an extension; a name with a path probed only
 * as given. The probe records each candidate and finds one of them. */
/* fx-win16beta round 2: TOOLHELP.DLL 66-68 and 71-77 (sdk/win16/host/toolhelp16.inc) through the production
 * dispatcher. The callbacks are oracle code in one segment: 0 answers FALSE, 8 TRUE, 24 FALSE (RETF 6: BOOL CALLBACK
 * (WORD, DWORD)), 80 calls OutputDebugString and answers FALSE; 16 passes a fault on (RETF), 20 restarts it (ADD SP,10
 * then IRET), 32 ends the task (ADD SP,10 then TerminateApp(NULL, UAE_BOX)), 64 returns to stub 0 (where a restarted
 * fault resumes). Expectations: the Windows 3.1 SDK TOOLHELP.H records, "Fault handling in Windows 3.1" (the frame),
 * KB Q99671/Q125689/Q107173 (chain order, FALSE passes on, nested notification ends the chain, NFY_RIP only with
 * NF_RIP), and the frame placement observed in Windows 3.1 TOOLHELP.DLL (eight words below the fault SP; a low stack
 * uses TOOLHELP's own stack with SP and SS, bit 15 of the number set). */
static void th_select(struct w16_host *h,unsigned task){assert(w16_host_enter(h,task));w16_host_leave(h);}
static uint32_t th_call(struct fixture *f,struct w16_host *h,unsigned task,const char *module,unsigned ordinal,
                        const uint16_t *words,unsigned count,uint32_t ret,int *done) {
    struct ciuki_w32_win16_args *r=&h->state[task].frame;
    for(unsigned n=0;n<count;n++){r->esp-=2;put(address(f,r->ss,r->esp,2),2,words[n]);}
    r->esp-=2;put(address(f,r->ss,r->esp,2),2,ret>>16);r->esp-=2;put(address(f,r->ss,r->esp,2),2,ret&65535u);
    uint32_t p=target(h,module,ordinal);r->cs=(uint16_t)(p>>16);r->eip=p&65535u;
    r->event=W32_W16_EXCEPTION;r->vector=13;r->error_code=W16_GP_ERROR_CODE(0xf0);
    return w16_host_event(h,task,done);
}
static void toolhelp_review(struct fixture *f,struct w16_host *h,unsigned i,const uint8_t *image,uint32_t n) {
    uint16_t cb;assert(!w16_global_alloc_code(&h->globals,0,128,0,&cb));cb=W16_GLOBAL_SELECTOR_OF(cb);
    uint32_t size;uint8_t *code=w16_global_pointer(&h->globals,cb,&size);assert(code && size>=128);
    static const uint8_t answers[]={0xb8,0,0,0xca,6,0, 0,0, 0xb8,1,0,0xca,6,0, 0,0, 0xcb,0,0,0, 0x83,0xc4,10,0xcf, 0xb8,0,0,0xca,6,0};
    memcpy(code,answers,sizeof(answers));
    static const uint8_t end[]={0x83,0xc4,10,0x68,0,0,0x68,0,0};unsigned at=32;memcpy(code+at,end,sizeof(end));at+=sizeof(end);
    call_code(code,&at,target(h,"TOOLHELP",77));code[64]=0xcb;
    uint16_t data;assert(!w16_global_alloc(&h->globals,W16_GMEM_ZEROINIT,1024,0,&data));data=W16_GLOBAL_SELECTOR_OF(data);
    memcpy(address(f,data,0,6),"hello",6);
    at=80;code[at++]=0x68;put(code+at,2,data);at+=2;code[at++]=0x68;put(code+at,2,0);at+=2;
    call_code(code,&at,target(h,"KERNEL",115));memcpy(code+at,answers,6);
    f->th_cs=cb;f->th_code=code;f->th_count=0;
    h->switch_pending=0;   /* main's w16_host_enter took the processor; that switch is not under test here */
    /* review r1 F6: FreeModule (by instance or module handle) and FreeLibrary never release the last use of the module
     * the running task runs: FALSE, the module stays loaded with its use. */
    {
        struct w16_module *own=&h->loader.modules[h->state[i].slot];assert(own->state && own->usage==1);
        uint16_t by_instance[1]={h->tasks[i].instance},by_module[1]={own->handle};
        assert(!(service(f,h,i,"KERNEL",46,by_instance,1)&65535) && own->state && own->usage==1);
        assert(!(service(f,h,i,"KERNEL",46,by_module,1)&65535) && own->state && own->usage==1);
        (void)service(f,h,i,"KERNEL",96,by_module,1);assert(own->state && own->usage==1);
    }
    unsigned j,k,m;
    assert(!w16_host_task(h,image,n,"FIXTURE.EXE"," /j","A=B\0",1,&j));
    assert(!w16_host_task(h,image,n,"FIXTURE.EXE"," /k","A=B\0",1,&k));
    assert(!w16_host_task(h,image,n,"FIXTURE.EXE"," /m","A=B\0",1,&m));
    th_select(h,i);
    uint16_t ti=h->tasks[i].handle,tj=h->tasks[j].handle,tk=h->tasks[k].handle,tm=h->tasks[m].handle,bogus=0x1234;
    assert(bogus!=ti && bogus!=tj && bogus!=tk && bogus!=tm);
    /* NotifyRegister(hTask, lpfn, wFlags): one callback per task, NULL the caller; a handle that is no task and a
     * pointer that is no code are refused (Windows 3.1 would take them and fault at the next notification). */
    uint16_t reg[4]={0,cb,0,3};
    assert((service(f,h,i,"TOOLHELP",73,reg,4)&65535)==1);
    assert(!(service(f,h,i,"TOOLHELP",73,reg,4)&65535));
    reg[0]=bogus;assert(!(service(f,h,i,"TOOLHELP",73,reg,4)&65535));
    reg[0]=tk;reg[1]=data;assert(!(service(f,h,i,"TOOLHELP",73,reg,4)&65535));
    reg[1]=cb;reg[2]=8;reg[3]=0;assert((service(f,h,i,"TOOLHELP",73,reg,4)&65535)==1);
    reg[0]=tj;reg[2]=24;reg[3]=1;assert((service(f,h,i,"TOOLHELP",73,reg,4)&65535)==1);
    assert(h->notify_count==3);
    /* NFY_OUTSTR: registration order; TRUE (entry 8) ends the chain, so entry 24 is not called. */
    uint16_t out[2]={data,0};service(f,h,i,"KERNEL",115,out,2);
    assert(f->th_count==2 && f->th_seen[0].id==11 && f->th_seen[0].who==0 && f->th_seen[1].id==11 && f->th_seen[1].who==8);
    assert(f->th_seen[0].data==w16_far(data,0) && f->th_seen[0].current==i);
    /* NFY_LOGPARAMERROR {14, wErrCode, lpfnErrorAddr, lpBadParam}, NFY_LOGERROR {10, wErrCode, lpInfo}. */
    f->th_count=0;uint16_t param[5]={0x6001,0x1111,0x2222,0x3333,0x4444};service(f,h,i,"KERNEL",325,param,5);
    assert(f->th_count==2 && f->th_seen[0].id==13 && get(f->th_seen[0].record,4)==14 && get(f->th_seen[0].record+4,2)==0x6001);
    assert(get(f->th_seen[0].record+6,4)==0x11112222 && get(f->th_seen[0].record+10,4)==0x33334444);
    f->th_count=0;uint16_t logged[3]={0x0101,0x5555,0x6666};service(f,h,i,"KERNEL",324,logged,3);
    assert(f->th_count==2 && f->th_seen[0].id==12 && get(f->th_seen[0].record,4)==10 && get(f->th_seen[0].record+4,2)==0x0101);
    assert(get(f->th_seen[0].record+6,4)==0x55556666);
    /* A task switch: NFY_TASKOUT with the outgoing task current, then NFY_TASKIN, only to NF_TASKSWITCH callbacks. */
    f->th_count=0;h->last_task=ti;h->switch_from=tk;h->switch_pending=1;
    struct w16_callback_frame call={.target=w16_far(cb,16),.returns=W16_RET_WORD};uint32_t result;
    assert(w16_host_callback(h,&h->tasks[i],&call,&result) && !h->switch_pending && f->th_count==4);
    assert(f->th_seen[0].id==9 && f->th_seen[0].who==0 && f->th_seen[0].current==k);
    assert(f->th_seen[1].id==9 && f->th_seen[1].who==24 && f->th_seen[1].current==k);
    assert(f->th_seen[2].id==8 && f->th_seen[2].who==0 && f->th_seen[2].current==i);
    assert(f->th_seen[3].id==8 && f->th_seen[3].who==24 && h->binding.current==&h->tasks[i]);
    /* TerminateApp(other task, NO_UAE_BOX): the call returns; the task ends with FFh where it next runs, after
     * NFY_STARTTASK, and NFY_EXITTASK runs in it; its own registration goes. */
    f->th_count=0;unsigned faults=f->faults;uint16_t term[2]={tj,1};service(f,h,i,"TOOLHELP",77,term,2);
    assert(h->state[j].terminate==1 && f->faults==faults && !f->th_count && !f->boxes);
    assert(!w16_host_execute(h,j));th_select(h,i);
    assert(!(h->tasks[j].flags&W16_TASK_LIVE) && h->state[j].exit_code==0xff && h->notify_count==2 && f->th_count==4);
    assert(f->th_seen[0].id==4 && f->th_seen[0].current==j && f->th_seen[0].who==0 && f->th_seen[1].who==8);
    assert(f->th_seen[2].id==5 && (f->th_seen[2].data&255)==0xff && f->th_seen[2].current==j && f->th_seen[3].who==8);
    /* KB Q99671: a notification a callback raises goes through the chain, and the running chain ends there. */
    uint16_t one[1]={tk};assert((service(f,h,i,"TOOLHELP",74,one,1)&65535)==1);
    assert(!(service(f,h,i,"TOOLHELP",74,one,1)&65535));
    reg[0]=tm;reg[2]=80;reg[3]=0;assert((service(f,h,i,"TOOLHELP",73,reg,4)&65535)==1);
    reg[0]=tk;reg[2]=24;reg[3]=1;assert((service(f,h,i,"TOOLHELP",73,reg,4)&65535)==1);
    f->th_count=0;f->th_nest=1;service(f,h,i,"KERNEL",324,logged,3);
    assert(f->th_count==5 && f->th_nest==3);
    assert(f->th_seen[0].id==12 && f->th_seen[0].who==0 && f->th_seen[1].id==12 && f->th_seen[1].who==80);
    assert(f->th_seen[2].id==11 && f->th_seen[2].who==0 && f->th_seen[3].id==11 && f->th_seen[3].who==80);
    assert(f->th_seen[4].id==11 && f->th_seen[4].who==24);   /* LOGERROR never reaches entry 24 */
    /* FatalExit: NFY_RIP {14, wIP, wCS, wSS, wBP, wExitCode} only to NF_RIP callbacks, then the task ends. */
    struct w16_regs *mr=&h->tasks[m].regs;
    h->state[m].frame=(struct ciuki_w32_win16_args){.cs=mr->cs,.ss=mr->ss,.ds=mr->ds,.esp=mr->esp,.eip=mr->ip,.ebp=0x1e0,.eflags=0x202};
    th_select(h,m);f->th_count=0;int done=0;uint16_t code55[1]={0x55};
    assert(!th_call(f,h,m,"KERNEL",1,code55,1,w16_far(cb,64),&done) && done && h->state[m].exit_code==0x55);
    assert(f->th_count==1 && f->th_seen[0].id==7 && f->th_seen[0].who==0 && f->th_seen[0].current==m);
    const uint8_t *rip=f->th_seen[0].record;
    assert(get(rip,4)==14 && get(rip+4,2)==64 && get(rip+6,2)==cb && get(rip+8,2)==mr->ss && get(rip+10,2)==0x1e0 && get(rip+12,2)==0x55);
    th_select(h,i);
    /* InterruptRegister(hTask, lpfn): every callback sees every task's fault, in registration order. */
    uint16_t fault_reg[3]={0,cb,16};
    assert((service(f,h,i,"TOOLHELP",75,fault_reg,3)&65535)==1 && h->toolhelp_return && h->toolhelp_stack);
    assert(!(service(f,h,i,"TOOLHELP",75,fault_reg,3)&65535));
    fault_reg[0]=tk;fault_reg[2]=20;assert((service(f,h,i,"TOOLHELP",75,fault_reg,3)&65535)==1);
    uint16_t stack;assert(!w16_global_alloc(&h->globals,W16_GMEM_ZEROINIT,2048,0,&stack));stack=W16_GLOBAL_SELECTOR_OF(stack);
    th_select(h,k);
    struct ciuki_w32_win16_args *r=&h->state[k].frame;
    *r=(struct ciuki_w32_win16_args){.cs=cb,.eip=64,.ss=stack,.esp=0x400,.eax=0xabcd,.eflags=0x202};
    r->esp-=2;put(address(f,stack,r->esp,2),2,h->stubs.selector);r->esp-=2;put(address(f,stack,r->esp,2),2,0);
    r->event=W32_W16_EXCEPTION;r->vector=0;r->error_code=0;
    assert(!w16_host_event(h,k,&done) && !done && r->cs==cb && r->eip==16 && r->ss==stack && r->esp==0x3ec);
    const uint8_t *frame=address(f,stack,0x3ec,20);
    assert(!get(frame,2) && get(frame+2,2)==h->toolhelp_return && get(frame+4,2)==0xabcd && !get(frame+6,2) && get(frame+8,2));
    assert(get(frame+10,2)==64 && get(frame+12,2)==cb && get(frame+14,2)==0x202);
    assert(!get(frame+16,2) && get(frame+18,2)==h->stubs.selector);   /* SP+10h/12h: the faulting stack's own words */
    for(unsigned step=0;step<4 && !done;step++) {
        assert(!run(f,r) && !w16_host_event(h,k,&done));
        if(!step)assert(r->cs==cb && r->eip==20 && r->esp==0x3ec);   /* RETF: the next callback, same frame */
    }
    assert(done && r->esp==0x400 && !h->dying);   /* IRET resumed at the fault with its SP; stub 0 reached */
    /* A low-stack fault: TOOLHELP's own stack, ten words, bit 15 set; the second callback ends the task with the
     * application-error report of that fault. */
    th_select(h,i);
    assert((service(f,h,i,"TOOLHELP",76,one,1)&65535)==1 && !(service(f,h,i,"TOOLHELP",76,one,1)&65535));
    fault_reg[2]=32;assert((service(f,h,i,"TOOLHELP",75,fault_reg,3)&65535)==1);
    th_select(h,k);done=0;
    *r=(struct ciuki_w32_win16_args){.cs=cb,.eip=64,.ss=stack,.esp=0x40,.eax=0x1111,.eflags=0x202,
        .event=W32_W16_EXCEPTION,.vector=13,.error_code=0};
    assert(!w16_host_event(h,k,&done) && !done && r->cs==cb && r->eip==16 && r->ss==h->toolhelp_stack && r->esp==4096-20);
    frame=address(f,h->toolhelp_stack,4096-20,20);
    assert(get(frame+4,2)==0x1111 && get(frame+6,2)==0x800d && get(frame+10,2)==64 && get(frame+16,2)==0x40 && get(frame+18,2)==stack);
    faults=f->faults;unsigned boxes=f->boxes;
    for(unsigned step=0;step<4 && !done;step++)assert(!run(f,r) && !w16_host_event(h,k,&done));
    assert(done && h->state[k].exit_code==0xff && h->state[k].exiting && h->state[k].terminate==2);
    /* review r1 F2: the UAE box is FatalAppExit's system-modal message box naming the module, not a fault report */
    assert(f->faults==faults && f->boxes==boxes+1 && !strcmp(f->box_caption,"RUNTEST") && f->box_flags==0x1010);
    th_select(h,i);
    /* review r1 F1: TerminateApp(NULL) from a fault handler whose fault happened inside a callback (a window procedure:
     * the bridge calls it at callback depth >= 1) ends that task only. pc:0 is the faulting callback (INT 3, no task
     * hook: the breakpoint TOOLHELP reports), pc:16 the task code that calls MessageBeep, whose native body runs pc:0
     * (MOV AX,1111h; PUSH 0; CALL USER.104; then MOV AX,5555h; RETF, which must never run). The registered interrupt
     * callbacks: i's at 16 (RETF: passes on), k's at 32 (ADD SP,10; TerminateApp(NULL, UAE_BOX)). */
    h->state[k].frame.ss=stack;h->state[k].frame.esp=0x400;   /* k's end is not under test: its frame leaves TOOLHELP's stack */
    uint16_t probe;assert(!w16_global_alloc_code(&h->globals,0,64,0,&probe));probe=W16_GLOBAL_SELECTOR_OF(probe);
    uint8_t *pc=w16_global_pointer(&h->globals,probe,&size);assert(pc && size>=64);
    pc[0]=0xcd;pc[1]=0x03;pc[2]=0xcb;
    at=16;static const uint8_t before[]={0xb8,0x11,0x11,0x68,0,0};memcpy(pc+at,before,sizeof(before));at+=sizeof(before);
    call_code(pc,&at,target(h,"USER",104));unsigned resume=at;
    static const uint8_t after[]={0xb8,0x55,0x55,0xcb};memcpy(pc+at,after,sizeof(after));
    unsigned p,q,u,w;
    assert(!w16_host_task(h,image,n,"FIXTURE.EXE"," /p","A=B\0",1,&p));
    assert(!w16_host_task(h,image,n,"FIXTURE.EXE"," /q","A=B\0",1,&q));
    assert(!w16_host_task(h,image,n,"FIXTURE.EXE"," /u","A=B\0",1,&u));
    assert(!w16_host_task(h,image,n,"FIXTURE.EXE"," /w","A=B\0",1,&w));
    uint16_t low;assert(!w16_global_alloc(&h->globals,W16_GMEM_ZEROINIT,256,0,&low));low=W16_GLOBAL_SELECTOR_OF(low);
    {const unsigned started[4]={p,q,u,w};
     for(unsigned x=0;x<4;x++){const struct w16_regs *xr=&h->tasks[started[x]].regs;
        h->state[started[x]].frame=(struct ciuki_w32_win16_args){.cs=xr->cs,.ss=xr->ss,.ds=xr->ds,.esp=xr->esp,.eip=xr->ip,.eflags=0x202};}}
    /* (a) the faulting callback called directly at depth 1, the task with SEM_NOGPFAULTERRORBOX: no box. Before the
     * fix the callback level failed its stack-balance check and the whole group died with a second fault report. */
    th_select(h,p);h->switch_pending=0;f->th_count=0;faults=f->faults;boxes=f->boxes;h->state[p].error_mode=2;
    struct ciuki_w32_win16_args entered=h->state[p].frame;
    struct w16_callback_frame bad={.target=w16_far(probe,0),.returns=W16_RET_WORD};uint32_t answer=0;
    assert(w16_host_callback(h,&h->tasks[p],&bad,&answer));
    assert(!h->dying && h->state[p].terminate==2 && h->state[p].exiting && h->state[p].exit_code==0xff && !h->tasks[p].depth);
    assert(!h->state[p].escaped && h->state[p].frame.ss==entered.ss && h->state[p].frame.esp==entered.esp);
    assert(f->faults==faults && f->boxes==boxes);
    /* (b) task code -> MessageBeep -> the faulting callback (depth 2 -> 1): the callback returns, and the task ends
     * where MessageBeep returns; AX keeps 1111h. */
    th_select(h,q);h->switch_pending=0;f->th_count=0;faults=f->faults;boxes=f->boxes;
    uint32_t nested=f->nested;f->nested=w16_far(probe,0);f->task=q;f->beep_probe=1;f->beep_ok=-1;unsigned beeps=f->native_calls;
    struct w16_callback_frame outer={.target=w16_far(probe,16),.returns=W16_RET_WORD};answer=0;
    assert(w16_host_callback(h,&h->tasks[q],&outer,&answer));
    assert(f->beep_ok==1 && f->native_calls==beeps+1 && (answer&65535)==0x1111);
    assert(!h->dying && h->state[q].terminate==2 && h->state[q].exiting && h->state[q].exit_code==0xff && !h->tasks[q].depth);
    assert(f->faults==faults && f->boxes==boxes+1 && !strcmp(f->box_caption,"RUNTEST"));
    /* (c) the same from depth 0 with a low stack: the fault frame goes on TOOLHELP's own stack, so the callback level
     * escapes at the fault (callback_locked keeps that frame, MessageBeep's callback answers failure) and the handlers
     * run at depth 0 when MessageBeep returns; TerminateApp ends the task there, and nothing after it runs. */
    th_select(h,u);h->switch_pending=0;f->th_count=0;faults=f->faults;boxes=f->boxes;f->task=u;f->beep_ok=-1;beeps=f->native_calls;
    h->state[u].frame.ss=low;h->state[u].frame.esp=0x88;done=0;
    uint16_t beep_word[1]={0};
    assert(!th_call(f,h,u,"USER",104,beep_word,1,w16_far(probe,(uint16_t)resume),&done) && !done);
    assert(f->beep_ok==0 && f->native_calls==beeps+1 && !h->tasks[u].depth && h->state[u].frame.cs==cb && h->state[u].frame.eip==16);
    assert((h->state[u].frame.ss|3u)==(h->toolhelp_stack|3u));   /* the escaped level's frame: the handler, at depth 0 */
    r=&h->state[u].frame;
    for(unsigned step=0;step<4 && !done;step++)assert(!run(f,r) && !w16_host_event(h,u,&done));
    assert(done && !h->dying && h->state[u].terminate==2 && h->state[u].exiting && h->state[u].exit_code==0xff);
    assert(!h->state[u].escaped && !h->tasks[u].depth && f->faults==faults && f->boxes==boxes+1);
    h->state[u].frame.ss=low;h->state[u].frame.esp=0x88;   /* u's end is not under test: its frame leaves TOOLHELP's stack */
    f->beep_probe=0;f->task=i;f->nested=nested;
    /* (d) TerminateApp(another task, UAE_BOX): the box names that task's module, shown from the caller's thread; the
     * task is marked to end where it next runs; no fault report. */
    th_select(h,i);boxes=f->boxes;faults=f->faults;uint16_t tw=h->tasks[w].handle;
    uint16_t kill[2]={tw,0};service(f,h,i,"TOOLHELP",77,kill,2);th_select(h,i);
    assert(h->state[w].terminate==1 && !h->state[w].exiting && f->boxes==boxes+1 && !strcmp(f->box_caption,"RUNTEST") && f->faults==faults);
    /* review r1 F3: a notification chain whose callback cannot run (a MakeProcInstance thunk freed after its
     * registration) gives the record's room back: LogError returns with the task's own SP (service checks it). */
    f->th_count=0;uint16_t make[3]={cb,0,0};uint32_t thunk=service(f,h,i,"KERNEL",51,make,3);assert(thunk>>16);
    uint16_t stale_reg[4]={tw,(uint16_t)(thunk>>16),(uint16_t)thunk,0};assert((service(f,h,i,"TOOLHELP",73,stale_reg,4)&65535)==1);
    uint16_t free_thunk[2]={(uint16_t)(thunk>>16),(uint16_t)thunk};(void)service(f,h,i,"KERNEL",52,free_thunk,2);
    (void)service(f,h,i,"KERNEL",324,logged,3);assert(f->th_count==3 && !h->dying);
    uint16_t wone[1]={tw};assert((service(f,h,i,"TOOLHELP",74,wone,1)&65535)==1);
    /* (e) a notification callback that calls TerminateApp(NULL) (pc:32: PUSH 0, PUSH 0, CALL TOOLHELP.77, then TRUE,
     * which must never run): the chain ends there (u's callback, registered after it, is not called) and the task ends
     * where LogError returns. */
    at=32;static const uint8_t self_end[]={0x68,0,0,0x68,0,0};memcpy(pc+at,self_end,sizeof(self_end));at+=sizeof(self_end);
    call_code(pc,&at,target(h,"TOOLHELP",77));static const uint8_t yes_answer[]={0xb8,1,0,0xca,6,0};memcpy(pc+at,yes_answer,sizeof(yes_answer));
    assert(at+sizeof(yes_answer)<=64);
    unsigned x;assert(!w16_host_task(h,image,n,"FIXTURE.EXE"," /x","A=B\0",1,&x));
    {const struct w16_regs *xr=&h->tasks[x].regs;
     h->state[x].frame=(struct ciuki_w32_win16_args){.cs=xr->cs,.ss=xr->ss,.ds=xr->ds,.esp=xr->esp,.eip=xr->ip,.eflags=0x202};}
    uint16_t tx=h->tasks[x].handle,tu=h->tasks[u].handle;
    uint16_t xreg[4]={tx,probe,32,0},ureg[4]={tu,cb,0,0};
    assert((service(f,h,i,"TOOLHELP",73,xreg,4)&65535)==1 && (service(f,h,i,"TOOLHELP",73,ureg,4)&65535)==1);
    th_select(h,x);h->switch_pending=0;f->th_count=0;boxes=f->boxes;faults=f->faults;done=0;
    assert(!th_call(f,h,x,"KERNEL",324,logged,3,w16_far(probe,(uint16_t)resume),&done) && done);
    assert(f->th_count==3 && f->th_seen[2].who==24 && !h->dying && !h->tasks[x].depth);
    assert(h->state[x].terminate==2 && h->state[x].exiting && h->state[x].exit_code==0xff && f->boxes==boxes+1 && f->faults==faults);
    th_select(h,i);
    uint16_t xone[1]={tx},uone[1]={tu};
    assert((service(f,h,i,"TOOLHELP",74,xone,1)&65535)==1 && (service(f,h,i,"TOOLHELP",74,uone,1)&65535)==1);
    th_select(h,i);
    /* Stack traces over a BP chain (Windows frame convention: an odd saved BP marks a far frame). */
    uint8_t *entry=address(f,data,256,20);put(entry,4,20);
    put(address(f,data,0x200,6),2,0x211);put(address(f,data,0x202,2),2,0x42);put(address(f,data,0x204,2),2,0x1234);
    put(address(f,data,0x210,4),2,0x220);put(address(f,data,0x212,2),2,0x55);put(address(f,data,0x220,2),2,0);
    uint16_t csip[6]={data,256,data,0x2222,0x3333,0x200},next[2]={data,256};
    assert((service(f,h,i,"TOOLHELP",67,csip,6)&65535)==1);
    assert(get(entry,4)==20 && get(entry+4,2)==ti && get(entry+6,2)==data && get(entry+8,2)==0x200 && get(entry+10,2)==0x2222);
    assert(get(entry+12,2)==0x3333 && !get(entry+14,2) && !get(entry+16,2) && !get(entry+18,2));
    assert((service(f,h,i,"TOOLHELP",68,next,2)&65535)==1);
    assert(get(entry+8,2)==0x210 && get(entry+10,2)==0x1234 && get(entry+12,2)==0x42 && !get(entry+18,2));   /* FRAME_FAR */
    assert((service(f,h,i,"TOOLHELP",68,next,2)&65535)==1);
    assert(get(entry+8,2)==0x220 && get(entry+10,2)==0x1234 && get(entry+12,2)==0x55 && get(entry+18,2)==1);   /* FRAME_NEAR */
    assert(!(service(f,h,i,"TOOLHELP",68,next,2)&65535));
    put(entry,4,10);assert(!(service(f,h,i,"TOOLHELP",67,csip,6)&65535));put(entry,4,20);
    uint16_t first[3]={data,256,tk};const struct w16_regs *kr=&h->tasks[k].regs;
    assert((service(f,h,i,"TOOLHELP",66,first,3)&65535)==1);
    assert(get(entry+4,2)==tk && get(entry+6,2)==kr->ss && get(entry+8,2)==(kr->ebp&65535u));
    assert(get(entry+12,2)==get(address(f,kr->ss,kr->esp&65535u,2),2) && get(entry+10,2)==get(address(f,kr->ss,(kr->esp&65535u)+2,2),2));
    first[2]=bogus;assert(!(service(f,h,i,"TOOLHELP",66,first,3)&65535));
    /* SystemHeapInfo {12, wUserFreePercent, wGDIFreePercent, hUserSegment, hGDISegment}; MemManInfo in 4 KiB pages. */
    uint8_t *heap=address(f,data,300,12);put(heap,4,12);uint16_t heap_args[2]={data,300};
    assert((service(f,h,i,"TOOLHELP",71,heap_args,2)&65535)==1 && get(heap+4,2)==77 && get(heap+6,2)==66 && !get(heap+8,4));
    put(heap,4,10);assert(!(service(f,h,i,"TOOLHELP",71,heap_args,2)&65535));
    uint8_t *mm=address(f,data,400,42);put(mm,4,42);uint16_t mm_args[2]={data,400};
    assert((service(f,h,i,"TOOLHELP",72,mm_args,2)&65535)==1 && get(mm,4)==42);
    assert(get(mm+4,4)==200u<<20 && get(mm+8,4)==51200 && get(mm+12,4)==8192 && get(mm+16,4)==65536 && get(mm+20,4)==16384);
    assert(get(mm+24,4)==8192 && get(mm+28,4)==16384 && get(mm+32,4)==51200 && get(mm+36,4)==32768 && get(mm+40,2)==4096);
    /* Unregistration: TRUE once per registered task, FALSE after. */
    uint16_t none[1]={0},em[1]={tm};
    assert((service(f,h,i,"TOOLHELP",74,none,1)&65535)==1 && !(service(f,h,i,"TOOLHELP",74,none,1)&65535));
    assert((service(f,h,i,"TOOLHELP",74,one,1)&65535)==1 && (service(f,h,i,"TOOLHELP",74,em,1)&65535)==1 && !h->notify_count);
    assert((service(f,h,i,"TOOLHELP",76,none,1)&65535)==1 && (service(f,h,i,"TOOLHELP",76,one,1)&65535)==1 && !h->interrupt_count);
    f->th_cs=0;f->th_code=0;f->th_nest=0;
    puts("PASS review r1 TOOLHELP: TerminateApp(NULL) from a fault handler inside a callback (depth 1, depth 2 -> 1, TOOLHELP's own stack at depth 0) and from a notification callback ends that task only; UAE box as FatalAppExit's, none under SEM_NOGPFAULTERRORBOX; a failed chain gives its record's room back; FreeModule/FreeLibrary keep the running module");
    puts("PASS fx-win16beta TOOLHELP: NotifyRegister chain order, FALSE passes on, nested notification ends the chain, TASKOUT/TASKIN, STARTTASK/EXITTASK, RIP, LOG records; InterruptRegister frame below the fault SP and on TOOLHELP's stack, RETF chain, IRET restart, TerminateApp of another and of the current task; stack traces, SystemHeapInfo, MemManInfo");
}
static char probed[8][96];static unsigned probes;static const char *present;
static int record_probe(void *p,const char *candidate,char *out,uint32_t cap) {
    (void)p;if(probes<8){strncpy(probed[probes],candidate,95);probes++;}
    if(present && !strcmp(candidate,present)){snprintf(out,cap,"%s",candidate);return 1;}
    return 0;
}
static void search_order(void) {
    char out[128];
    const char *expected[]={"THUNK.DLL","C:\\WINDOWS\\THUNK.DLL","C:\\WINDOWS\\SYSTEM\\THUNK.DLL",
        "D:\\GAME\\THUNK.DLL","E:\\BIN\\THUNK.DLL","F:\\THUNK.DLL"};
    probes=0;present=0;
    assert(!w16_search("THUNK",".DLL","D:\\GAME\\SETUP.EXE","C:\\WINDOWS","C:\\WINDOWS\\SYSTEM","E:\\BIN;F:\\",record_probe,0,out,sizeof(out)));
    assert(probes==6);for(unsigned i=0;i<6;i++)assert(!strcmp(probed[i],expected[i]));
    present="C:\\WINDOWS\\SYSTEM\\thunk.dll";probes=0;
    assert(w16_search("thunk.dll",".DLL","D:\\GAME\\SETUP.EXE","C:\\WINDOWS","C:\\WINDOWS\\SYSTEM",0,record_probe,0,out,sizeof(out)));
    assert(probes==3 && !strcmp(out,present));
    probes=0;present=0;
    assert(!w16_search("A:\\SETUP\\X.DLL",".DLL","D:\\GAME\\SETUP.EXE","C:\\WINDOWS","C:\\WINDOWS\\SYSTEM","E:\\BIN",record_probe,0,out,sizeof(out)));
    assert(probes==1 && !strcmp(probed[0],"A:\\SETUP\\X.DLL"));
    puts("PASS fx-is5win16 Win16 search order: current directory, Windows, system, task directory, PATH (Windows 3.1 SDK)");
}
int main(int argc,char **argv){
    assert(argc==4);FILE *file=fopen(argv[1],"rb");assert(file);fseek(file,0,SEEK_END);long n=ftell(file);rewind(file);
    uint8_t *image=malloc((size_t)n);assert(fread(image,1,(size_t)n,file)==(size_t)n);fclose(file);
    file=fopen(argv[2],"rb");assert(file);fseek(file,0,SEEK_END);long dll_bytes=ftell(file);rewind(file);
    uint8_t *dll=malloc((size_t)dll_bytes);assert(fread(dll,1,(size_t)dll_bytes,file)==(size_t)dll_bytes);fclose(file);
    file=fopen(argv[3],"rb");assert(file);fseek(file,0,SEEK_END);long dep_bytes=ftell(file);rewind(file);
    uint8_t *dep=malloc((size_t)dep_bytes);assert(fread(dep,1,(size_t)dep_bytes,file)==(size_t)dep_bytes);fclose(file);
    for(unsigned cycle=0;cycle<200;cycle++) {
    struct fixture *f=calloc(1,sizeof(*f));f->tid=0x12340007;f->dll=dll;f->dll_bytes=(uint32_t)dll_bytes;f->dep=dep;f->dep_bytes=(uint32_t)dep_bytes;uint8_t *space=calloc(1,W16_MOCK_LINEAR_BYTES);
    w16_mock_init(&f->mock,space,alloc,free);struct w16_host *h=calloc(1,sizeof(*h));
    struct w16_host_ops ops={.tid=tid,.wait=wait_word,.wake=wake_word,.pause=pause_cpu,.resolve=resolve,.probe=probe,.fault=fault,.trace=trace,.dos=dos,
        .load32=load32,.free32=free32,.proc32=proc32,.call32=call32,.call_sl=call_sl,.launch_pe=launch_pe};
    const struct w16_run_ops runs={run};
    assert(!w16_host_init(h,&ops,f,&w16_mock_memory_ops,&f->mock,&w16_ldt_mock_ops,&f->mock,&runs,f,open_dll,f));
    unsigned i;
    if(!cycle) {
        uint8_t *priority=malloc((size_t)n);assert(priority);memcpy(priority,image,(size_t)n);
        uint32_t ne=get(priority+60,4),table=ne+get(priority+ne+34,2);
        put(priority+table+4,2,get(priority+table+4,2)|0x2000);
        struct ne_image *plan=calloc(1,sizeof(*plan));struct ne_error error;
        assert(!ne_parse(priority,(uint32_t)n,plan,&error));assert(ne_load_policy(plan,&error));
        assert(error.rule==NE_SEG_32BIT && error.file_offset==table+4 && error.segment==1);
        assert(!ne_load_policy_ex(plan,NE_POLICY_USE32,&error));
        /* fx-win16beta: the host's own policy is Windows 98's (tasks.c): segment flag 2000h loads as a 32-bit
         * segment without any launch opt-in, the descriptor's D/B bit set (Windows 98 SE GDI.EXE/DIBENG.DLL;
         * Wine NE_CreateSegment LDT_FLAGS_32BIT); the other segments keep 16-bit descriptors. */
        assert(h->load_policy&W16_LDR_ALLOW_USE32);
        {
            uint32_t slot,low,high;struct w16_load_error load_error;
            assert(!w16_ldr_load(&h->loader,priority,(uint32_t)n,"PRIORITY.EXE",h->load_policy,&slot,&load_error));
            assert(h->loader.modules[slot].policy&NE_POLICY_USE32);
            assert(!w16_sel_descriptor(&h->selectors,h->loader.modules[slot].seg_selector[0],&low,&high));
            assert(high&0x00400000u);
            for(uint32_t s=1;s<h->loader.modules[slot].image->segment_count;s++)
                if(h->loader.modules[slot].seg_selector[s] && !(h->loader.modules[slot].image->segments[s].flags&NE_SEG_FLAG_32BIT)) {
                    assert(!w16_sel_descriptor(&h->selectors,h->loader.modules[slot].seg_selector[s],&low,&high));
                    assert(!(high&0x00400000u));
                }
            assert(!w16_ldr_release(&h->loader,slot));
            printf("PASS fx-win16beta NE 2000h: USE32 code descriptor by default, other segments 16-bit\n");
        }
        free(plan);free(priority);
        /* fx-is5win16b: the acc-installshield5 stub (scripts/test/
         * iso_fixtures.py is5_ne_stub: a 256-byte Windows NE header, no
         * segments, no entry point) has no missing builtin import, and the
         * Win16 loader refuses it, so the host takes the logged
         * win16-load-error fallback (main.c) and starts no task. */
        uint8_t stub[256]={0};stub[0]='M';stub[1]='Z';put(stub+60,4,0x80);stub[0x80]='N';stub[0x81]='E';
        put(stub+0x80+36,2,64);put(stub+0x80+64,2,4);stub[0x80+54]=2;
        char none[64];
        assert(w16_host_missing_import(h,stub,sizeof(stub),none,sizeof(none))!=1);
        unsigned refused=W16_TASKS_MAX;uint32_t load=w16_host_task(h,stub,sizeof(stub),"D:\\SETUP.EXE","","A=B\0",1,&refused);
        assert(load);for(unsigned t=0;t<W16_TASKS_MAX;t++)assert(!(h->tasks[t].flags&W16_TASK_LIVE));
        printf("PASS fx-is5win16b header-only IS5 stub: no missing import, Win16 load error %u (host fallback)\n",load);
    }
    if(cycle==1) {
        /* fx-win16beta round 2: a TOOLHELP registration present from the start (a task handle that never ends) sees
         * the task and module events of the whole run. */
        uint16_t th;assert(!w16_global_alloc_code(&h->globals,0,16,0,&th));th=W16_GLOBAL_SELECTOR_OF(th);
        uint32_t bytes;uint8_t *code=w16_global_pointer(&h->globals,th,&bytes);
        const uint8_t no[]={0xb8,0,0,0xca,6,0};memcpy(code,no,sizeof(no));
        h->notify[0].callback=w16_far(th,0);h->notify[0].task=0x7777;h->notify[0].flags=0;h->notify_count=1;
        f->th_cs=th;f->th_count=0;f->host=h;
    }
    if(cycle==2) {
        /* review r1 F4: an interrupt registration in other code survives; FIXDLL's LibMain adds a notification and an
         * interrupt registration in FIXDLL's own code (run), which go when FIXDLL is freed at the task's end. */
        uint16_t keep;assert(!w16_global_alloc_code(&h->globals,0,16,0,&keep));keep=W16_GLOBAL_SELECTOR_OF(keep);
        h->interrupts[0].callback=w16_far(keep,0);h->interrupts[0].task=0x7777;h->interrupt_count=1;f->th_dll=1;
    }
    assert(!w16_host_task(h,image,(uint32_t)n,"FIXTURE.EXE"," /fixture","A=B\0",1,&i));
    f->host=h;f->task=i;
    for(unsigned m=0;m<W16_MODULES_MAX;m++)if(!strcmp(h->loader.modules[m].name,"FIXDLL"))f->dll_cs=h->loader.modules[m].seg_selector[0];
    for(unsigned m=0;m<W16_MODULES_MAX;m++)if(!strcmp(h->loader.modules[m].name,"DEPDLL"))f->dep_cs=h->loader.modules[m].seg_selector[0];
    assert(f->dll_cs && f->dep_cs);
    assert(!w16_host_execute(h,i));assert(f->trace==6 && !f->faults && h->state[i].exit_code==7);
    assert(f->lib_entries==2 && f->weps==2 && f->wep_order[0]==f->dll_cs && f->wep_order[1]==f->dep_cs);
    assert(!(h->tasks[i].flags&W16_TASK_LIVE));assert(!h->token && !h->recursion);
    if(cycle==2) {
        assert(f->th_dll==2 && !h->notify_count && h->interrupt_count==1 && h->interrupts[0].task==0x7777);
        assert((h->interrupts[0].callback>>16)!=f->dll_cs);
        h->interrupt_count=0;f->th_dll=0;
        puts("PASS review r1 TOOLHELP registrations in a DLL's code go when the DLL is freed; others stay");
    }
    if(cycle==1) {
        /* NFY_STARTTASK first; NFY_LOADSEG {16, wSelector, wSegNum, wType, wcInstance, lpstrModuleName} for each
         * segment of DEPDLL, FIXDLL and the program; NFY_STARTDLL {10, hModule, wCS, wIP}, the dependency first;
         * NFY_EXITTASK with the exit code; then NFY_DELMODULE and NFY_FREESEG for the three modules. */
        unsigned loads=0,dlls=0,exits=0,dels=0,frees=0;
        assert(f->th_count==19 && f->th_seen[0].id==4);
        for(unsigned k=1;k<f->th_count;k++) {
            const uint8_t *rec=f->th_seen[k].record;const char *name=f->th_seen[k].name;
            switch(f->th_seen[k].id) {
            case 1:loads++;assert(!exits && get(rec,4)==16 && get(rec+4,2) && (get(rec+6,2)==1 || get(rec+6,2)==2));
                assert(get(rec+8,2)==(get(rec+6,2)==2) && (!strcmp(name,"DEPDLL") || !strcmp(name,"FIXDLL") || !strcmp(name,"RUNTEST")));break;
            case 3:assert(!exits && get(rec,4)==10 && get(rec+4,2) && !get(rec+8,2));
                assert(get(rec+6,2)==(dlls?f->dll_cs:f->dep_cs));dlls++;break;
            case 5:exits++;assert(loads==6 && dlls==2 && (f->th_seen[k].data&255)==7);break;
            case 6:dels++;assert(exits);break;
            case 2:frees++;assert(exits && dels);break;
            default:assert(0);
            }
        }
        assert(loads==6 && dlls==2 && exits==1 && dels==3 && frees==6);
        h->notify_count=0;f->th_cs=0;
        puts("PASS fx-win16beta TOOLHELP whole run: STARTTASK, LOADSEG per segment with the module name, STARTDLL dependency first, EXITTASK with the exit code, DELMODULE and FREESEG");
    }
    /* Further API/callback probes belong to a live task. An exited task's
     * selectors, PSP and instances are deliberately no longer usable. */
    assert(!w16_host_task(h,image,(uint32_t)n,"FIXTURE.EXE"," /fixture","A=B\0",1,&i));
    struct w16_regs *regs=&h->tasks[i].regs;
    h->state[i].frame=(struct ciuki_w32_win16_args){.cs=regs->cs,.ss=regs->ss,.ds=regs->ds,.es=regs->es,
        .esp=regs->esp,.eip=regs->ip,.eflags=regs->flags};
    /* A callback enters the actual dispatcher and returns through stub 0. */
    assert(w16_host_enter(h,i));if(!cycle){review(f,h,i);toolhelp_review(f,h,i,image,(uint32_t)n);}uint32_t result;
    uint16_t ds=h->tasks[i].dgroup;
    if(!cycle) {
        /* fx-installcompat: KERNEL.WinExec of a Win32 image starts the file
         * the 16-bit search found, by its full quoted path, with the tail and
         * show command; before, CreateProcess got the typed "pechild.EXE"
         * and searched again in the Win32 order. */
        memcpy(address(f,ds,820,11),"pechild /s",11);
        uint16_t exec[]={ds,820,3};
        assert((service(f,h,i,"KERNEL",166,exec,3)&65535)==33);
        assert(!strcmp(f->launched,"\"C:\\Game Setup\\PECHILD.EXE\" /s") && f->launched_show==3);
        puts("PASS fx-installcompat Win16 WinExec: a Win32 child is the file the 16-bit search found, quoted, tail and show kept");
        /* fx-dosfromwin: WinExec of an MS-DOS program and of a batch file
         * goes to CreateProcess (the kernel starts the DOS agent) with the
         * found file; before, the NE loader refused both with error 11. */
        memcpy(address(f,ds,820,14),"dosprog /x /y",14);
        uint16_t dos_exec[]={ds,820,1};
        assert((service(f,h,i,"KERNEL",166,dos_exec,3)&65535)==33);
        assert(!strcmp(f->launched,"\"C:\\GAMES\\DOSPROG.EXE\" /x /y") && f->launched_show==1);
        memcpy(address(f,ds,820,10),"setup.bat",10);
        uint16_t bat_exec[]={ds,820,7};
        assert((service(f,h,i,"KERNEL",166,bat_exec,3)&65535)==33);
        assert(!strcmp(f->launched,"\"C:\\GAMES\\SETUP.BAT\"") && f->launched_show==7);
        puts("PASS fx-dosfromwin Win16 WinExec: an MS-DOS program and a batch file start through CreateProcess with the found file, tail and show");
        search_order();
        /* fx-is5win16: the IS5 primary/fallback decision. Every builtin
         * import of the fixture binds; an ordinal USER does not export is
         * named. The loader itself still binds it as an undefined dynalink. */
        char missing[64];
        assert(w16_host_missing_import(h,image,(uint32_t)n,missing,sizeof(missing))==0 && !missing[0]);
        uint8_t *patched=malloc((size_t)n);assert(patched);memcpy(patched,image,(size_t)n);
        unsigned replaced=0;
        for(long at=0;at+8<=n;at++)
            if(patched[at]==3 && patched[at+1]==1 && patched[at+4]==2 && !patched[at+5] && patched[at+6]==5 && !patched[at+7]) {
                patched[at+6]=0xe7;patched[at+7]=3;replaced++;break;   /* USER.5 InitApp -> USER.999 */
            }
        assert(replaced==1);
        assert(w16_host_missing_import(h,patched,(uint32_t)n,missing,sizeof(missing))==1 && !strcmp(missing,"USER.999"));
        free(patched);
        puts("PASS fx-is5win16 IS5 admission check: builtin imports bind, a missing USER ordinal is named");
    }
    memcpy(address(f,ds,600,10),"WINMEM32\0",9);
    memcpy(address(f,ds,640,20),"GetWinMem32Version",19);
    uint16_t get_module[]={ds,600};uint32_t module=service(f,h,i,"KERNEL",47,get_module,2)&65535;
    assert(module==0xff08);
    uint16_t get_proc[]={(uint16_t)module,ds,640};uint32_t found=service(f,h,i,"KERNEL",50,get_proc,3);
    int32_t bound=w16_stubs_lookup(&h->stubs,(uint16_t)(found>>16),(uint16_t)found);
    assert(bound>0 && !strcmp(h->stubs.entries[bound].export_entry->name,"GetWinMem32Version"));
    uint16_t no_ordinal[]={(uint16_t)module,0,0};assert(!service(f,h,i,"KERNEL",50,no_ordinal,3));
    uint16_t catch_args[]={ds,700};assert(!(service(f,h,i,"KERNEL",55,catch_args,2)&65535));
    uint16_t throw_args[]={ds,700,0};assert(!(service(f,h,i,"KERNEL",56,throw_args,3)&65535));
    assert(!h->state[i].escaped); /* Throw(0) stays zero and ordinary flow stays active. */
    memcpy(address(f,ds,750,9),"FILE.DAT",9);memcpy(address(f,ds,760,5),"SHARE",5);
    uint16_t file_open[]={ds,750,0};assert((service(f,h,i,"KERNEL",83,file_open,3)&65535)==5);
    uint16_t file_io[]={5,ds,760,5};assert((service(f,h,i,"KERNEL",86,file_io,4)&65535)==5);
    uint16_t file_seek[]={5,0,0,0};assert(!service(f,h,i,"KERNEL",84,file_seek,4));
    memset(address(f,ds,760,5),0,5);assert((service(f,h,i,"KERNEL",82,file_io,4)&65535)==5);
    assert(!memcmp(address(f,ds,760,5),"SHARE",5));uint16_t file_close[]={5};assert(!(service(f,h,i,"KERNEL",81,file_close,1)&65535));
    struct ciuki_w32_win16_args original=h->state[i].frame;
    struct ciuki_w32_win16_args *version=&h->state[i].frame;
    version->eip=224;version->eax=0x1234160a;version->ebx=0x56780000;version->ecx=0x9abc0000;
    version->event=W32_W16_EXCEPTION;version->vector=13;version->error_code=W16_GP_ERROR_CODE(0x2f);
    int done;assert(!w16_host_event(h,i,&done) && !done);
    assert(version->eax==0x12340000 && version->ebx==0x5678040a && version->ecx==0x9abc0003 && version->eip==226);
    *version=original;
    struct w16_callback_frame call={.target=w16_far(h->state[i].frame.cs,128),.count=5,.returns=W16_RET_LONG,.kind=W16_CB_CUSTOM};
    /* The last task event is in its original segment; callback oracle code is at 128. */
    assert(w16_host_callback(h,&h->tasks[i],&call,&result));assert(result==0x12345678);
    /* Leave a suspended flat API frame below Catch's saved SP. Throw runs
     * through the actual callback dispatcher and escapes without C longjmp. */
    struct ciuki_w32_win16_args saved_frame=h->state[i].frame;
    h->state[i].frame.esp-=2;call.target=w16_far(saved_frame.cs,160);call.count=0;
    assert(!w16_host_callback(h,&h->tasks[i],&call,&result));
    assert(h->state[i].escaped && !h->tasks[i].depth && !h->state[i].frame.eax);
    assert(h->state[i].frame.esp==saved_frame.esp);
    h->state[i].escaped=0;h->state[i].frame=saved_frame;
    uint16_t data,alias;assert(!w16_global_alloc(&h->globals,0,0x20000,h->tasks[i].handle,&data));
    assert(!w16_sel_width(&h->selectors,data,true));assert(!w16_sel_alias(&h->selectors,data,true,&alias));
    uint32_t bytes;uint8_t *block=w16_global_pointer(&h->globals,data,&bytes);
    const uint8_t code[]={0xb8,0xef,0xbe,0xad,0xde,0xca,8,0};memcpy(block+0x12000,code,sizeof(code));
    uint32_t values[]={1,2};
    assert(!w16_host_call32(h,i,(struct w16_address32){0x12000,alias,0},values,2,&result));assert(result==0xdeadbeef);
    /* CS.D and SS.B are independent: repeat with a full ESP above 64 KiB. */
    uint16_t old_ss=h->state[i].frame.ss;uint32_t old_esp=h->state[i].frame.esp;
    h->state[i].frame.ss=data;h->state[i].frame.esp=0x18000;
    assert(!w16_host_call32(h,i,(struct w16_address32){0x12000,alias,0},values,2,&result));
    assert(result==0xdeadbeef && h->state[i].frame.esp==0x18000);
    assert(service(f,h,i,"KERNEL",3,0,0)==W16_VERSION_GETVERSION);
    uint16_t file_name[]={h->tasks[i].module,ds,900,32};
    assert((service(f,h,i,"KERNEL",49,file_name,4)&65535)>0);
    assert(!strcmp((char *)address(f,ds,900,12),"FIXTURE.EXE"));
    h->state[i].frame.ss=old_ss;h->state[i].frame.esp=old_esp;
    uint32_t linear;assert(w16_linear32(&h->selectors,(struct w16_address32){0x20000,alias,0},1,false,&linear));
    assert(!w16_sel_free(&h->selectors,alias));assert(!w16_global_free(&h->globals,data));
    w16_host_leave(h);
    if(cycle>=100) {
        int done;
        if(cycle==100 || cycle==101 || cycle==102) {
            struct ciuki_w32_win16_args *r=&h->state[i].frame;unsigned vector=cycle==100?0x3c:cycle==101?0x3e:0x21;
            uint8_t *op=address(f,r->cs,224,3);op[0]=0xcd;op[1]=(uint8_t)vector;op[2]=0xc0;r->eip=224;   /* 3Ch with C0h: no ESC */
            r->event=W32_W16_EXCEPTION;r->vector=13;r->error_code=W16_GP_ERROR_CODE(vector);
            if(cycle==102){r->eax=0x2521;r->ds=ds;r->edx=0;}
            assert(w16_host_event(h,i,&done)==(cycle==102?487u:50u));
            assert(!strcmp(h->failure,cycle==102?"win16-interrupt-vector":"x87-emulator-form-unsupported"));
        } else if(cycle==103) {
            uint8_t *buf=address(f,ds,700,18);put(buf+12,2,0xffff);
            uint16_t throw_args[]={ds,700,1};f->expected_error=487;
            assert(service(f,h,i,"KERNEL",56,throw_args,3)==487);
            assert(!strcmp(h->failure,"win16-throw-invalid-frame"));
        } else if(cycle==104) {
            /* #1: a readable guest-authored table is not registered by a
             * paired DLL, even if its entry is a nonzero native address. */
            struct ciuki_w32_win16_args *r=&h->state[i].frame;uint32_t base;
            assert(!w16_sel_get_base(&h->selectors,ds,&base));put(address(f,ds,900,4),4,0x12345678);
            r->edx=base+900;r->ecx=0;f->expected_error=127;
            assert(service(f,h,i,"KERNEL",630,0,0)==127 && !strcmp(h->failure,"win16-thunk-target"));
        } else if(cycle==105) {
            const uint16_t unregistered[]={0x1234,0x5678,0,0,0,0};f->expected_error=127;
            assert(service(f,h,i,"KERNEL",517,unregistered,6)==127 && !strcmp(h->failure,"win16-thunk-target"));
        } else if(cycle==106) {
            memcpy(address(f,ds,512,11),"NATIVE.DLL",11);
            const uint16_t load_args[]={ds,512,0,0,0,0},proc_args[]={0x1000,0,0,1},free_args[]={0x1000,0},stale[]={0x1234,0x5678,0,0,0,0};
            assert(service(f,h,i,"KERNEL",513,load_args,6)==0x10000000 && service(f,h,i,"KERNEL",515,proc_args,4)==0x12345678);
            assert(service(f,h,i,"KERNEL",514,free_args,2)==1);f->expected_error=127;
            assert(service(f,h,i,"KERNEL",517,stale,6)==127 && !strcmp(h->failure,"win16-thunk-target"));
        } else if(cycle==107 || cycle==108) {
            /* fx-win16beta round 2: a fault every TOOLHELP callback passes on (RETF) takes the default action, the
             * fault report that ends the group (107); a low-stack fault while TOOLHELP's own stack is in use goes
             * there at once (108). */
            uint16_t pass;assert(!w16_global_alloc_code(&h->globals,0,16,0,&pass));pass=W16_GLOBAL_SELECTOR_OF(pass);
            uint32_t bytes;w16_global_pointer(&h->globals,pass,&bytes)[0]=0xcb;
            uint16_t reg[3]={0,pass,0};assert((service(f,h,i,"TOOLHELP",75,reg,3)&65535)==1);
            struct ciuki_w32_win16_args *r=&h->state[i].frame;uint32_t sp=r->esp&65535u;
            r->event=W32_W16_EXCEPTION;r->vector=0;r->error_code=0;
            if(cycle==107) {
                assert(!w16_host_event(h,i,&done) && !done && r->cs==pass && !r->eip && (r->esp&65535u)==sp-16);
                assert(!run(f,r) && r->cs==h->toolhelp_return);
            } else {r->ss=h->toolhelp_stack;r->esp=0x40;}
            assert(w16_host_event(h,i,&done)==11 && !strcmp(h->failure,"win16-cpu-fault"));
        } else {h->state[i].frame.event=W32_W16_SYSCALL_GATE;assert(w16_host_event(h,i,&done)==50);}
        assert(h->dying && h->ui.dying && f->faults==1);
    }
    assert(w16_host_destroy(h,cycle>=100));
    assert(h->selectors.used==W16_LDT_RESERVED && f->mock.allocated_count==W16_LDT_RESERVED);
    assert(!f->mock.commit_bytes && !f->mock.meta_live);free(h);free(space);free(f);
    }
    free(image);free(dll);free(dep);
    puts("PASS executable host: 100 normal/100 forced, nested and intra-level Throw, selector quarantine, chained vectors, x87 patches, reverse WEP dependencies, INT 3Ch segment-override x87 forms, NE 2000h USE32 by default and full ESP API frames, TOOLHELP notifications and fault callbacks, zero ledgers");return 0;
}
