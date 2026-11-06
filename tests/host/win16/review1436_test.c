/* Lifecycle and boundary regressions for the lead's 14:36 review. */
#define main earlier_execution_main
#include "host_execution_test.c"
#undef main
static unsigned revoked;
static unsigned reaped;
static void revoke(void *p,uintptr_t native){(void)p;assert(native==123);revoked++;}
static void reap_task(void *p,unsigned task) {
    struct fixture *f=p;struct w16_host_state *s=&f->host->state[task];
    if(s->exiting){assert(!(f->host->tasks[task].flags&W16_TASK_LIVE) && s->exit_code==7);reaped++;}
}
static struct fixture *fresh(const uint8_t *image,uint32_t size,const uint8_t *dll,uint32_t dn,
                             const uint8_t *dep,uint32_t bn,unsigned *task) {
    struct fixture *f=calloc(1,sizeof(*f));assert(f);f->tid=7;f->dll=dll;f->dll_bytes=dn;f->dep=dep;f->dep_bytes=bn;
    uint8_t *space=calloc(1,W16_MOCK_LINEAR_BYTES);w16_mock_init(&f->mock,space,alloc,free);
    struct w16_host *h=calloc(1,sizeof(*h));assert(h);f->host=h;
    struct w16_host_ops ops={.tid=tid,.wait=wait_word,.wake=wake_word,.pause=pause_cpu,.resolve=resolve,.probe=probe,.dos=dos};
    static const struct w16_run_ops runs={run};
    assert(!w16_host_init(h,&ops,f,&w16_mock_memory_ops,&f->mock,&w16_ldt_mock_ops,&f->mock,&runs,f,open_dll,f));
    assert(!w16_host_task(h,image,size,"KEEPER.EXE","","A=B\0",1,task));
    struct w16_regs *r=&h->tasks[*task].regs;
    h->state[*task].frame=(struct ciuki_w32_win16_args){.cs=r->cs,.ss=r->ss,.ds=r->ds,.es=r->es,
        .esp=r->esp,.eip=r->ip,.eflags=r->flags};
    assert(w16_host_enter(h,*task));return f;
}
static void dispose(struct fixture *f) {
    assert(w16_host_destroy(f->host,1));assert(!f->mock.commit_bytes && !f->mock.meta_live);
    free(f->host);free(f->mock.space);free(f);
}
static uint16_t library(struct fixture *f,unsigned task,const char *name) {
    struct w16_host *h=f->host;uint16_t ds=h->tasks[task].dgroup;
    strcpy((char *)address(f,ds,600,32),name);uint16_t words[]={ds,600};
    return (uint16_t)service(f,h,task,"KERNEL",95,words,2);
}
static void unload(struct fixture *f,unsigned task,uint16_t module) {
    service(f,f->host,task,"KERNEL",96,&module,1);
}
static uint8_t *read_image(const char *path,uint32_t *size) {
    FILE *file=fopen(path,"rb");assert(file);assert(!fseek(file,0,SEEK_END));long n=ftell(file);assert(n>0);rewind(file);
    uint8_t *bytes=malloc((size_t)n);assert(fread(bytes,1,(size_t)n,file)==(size_t)n);fclose(file);*size=(uint32_t)n;return bytes;
}
int main(int argc,char **argv) {
    assert(argc==5);uint32_t en,dn,bn;uint8_t *image=read_image(argv[2],&en),*dll=read_image(argv[3],&dn),*dep=read_image(argv[4],&bn);
    unsigned i;struct fixture *f=fresh(image,en,dll,dn,dep,bn,&i);struct w16_host *h=f->host;
    if(!strcmp(argv[1],"unload")) {
        uint16_t a=library(f,i,"FIXDLL");assert(a>=32);
        unsigned as,bs;assert(!w16_ldr_find(&h->loader,"FIXDLL",&as));assert(!w16_ldr_find(&h->loader,"DEPDLL",&bs));
        f->dll_cs=h->loader.modules[as].seg_selector[0];f->dep_cs=h->loader.modules[bs].seg_selector[0];
        h->ui.ops.revoke=revoke;
        h->ui.callbacks[0]=(struct w16ui_callback){.used=1,.native=123,.farproc=w16_far(f->dll_cs,24),.owner=h->tasks[i].handle};
        assert(h->init_count==2 && h->library_local[as] && h->library_local[bs]);
        h->binding.local=h->library_local[as];
        unload(f,i,a);
        assert(f->weps==2);assert(f->wep_order[0]==f->dll_cs && f->wep_order[1]==f->dep_cs);
        assert(!h->initialized[as] && !h->initialized[bs] && !h->init_count);
        assert(!h->library_local[as] && !h->library_local[bs]);
        assert(!h->binding.local);
        assert(revoked==1 && !h->ui.callbacks[0].used);
        f->weps=f->lib_entries=0;assert(library(f,i,"FIXDLL")>=32);assert(f->lib_entries==2);
        /* Shared dependencies survive until their final strong use, then
         * execute WEP exactly once; every fresh load executes LibEntry. */
        for(unsigned n=0;n<24;n++) {
            uint16_t b=library(f,i,"DEPDLL");a=library(f,i,"FIXDLL");unsigned before=f->weps;
            unload(f,i,a);assert(f->weps==before); /* earlier FIXDLL use */
            unload(f,i,a);assert(f->weps==before+1 && h->initialized[bs]==2);
            unload(f,i,b);assert(f->weps==before+2 && !h->initialized[bs]);
            a=library(f,i,"FIXDLL");assert(a>=32);
        }
    } else if(!strcmp(argv[1],"cycle")) {
        /* FIXDLL <-> DEPDLL: the loader collects the cycle as a unit at the
         * last FreeLibrary. Both WEPs run once, the host's per-module state
         * goes, and a fresh LoadLibrary initializes both again. */
        for(unsigned round=0;round<8;round++) {
            f->weps=f->lib_entries=0;
            uint16_t a=library(f,i,"FIXDLL");assert(a>=32);assert(f->lib_entries==2);
            unsigned as,bs;assert(!w16_ldr_find(&h->loader,"FIXDLL",&as));assert(!w16_ldr_find(&h->loader,"DEPDLL",&bs));
            assert(h->initialized[as]==2 && h->initialized[bs]==2 && h->init_count==2);
            unload(f,i,a);
            assert(f->weps==2);
            assert(w16_ldr_find(&h->loader,"FIXDLL",&as) && w16_ldr_find(&h->loader,"DEPDLL",&bs));
            assert(!h->init_count);
            for(unsigned k=0;k<W16_MODULES_MAX;k++)assert(h->initialized[k]!=2 || h->loader.modules[k].state);
        }
    } else if(!strcmp(argv[1],"failedinit")) {
        uint8_t *bad=malloc(dn);memcpy(bad,dll,dn);unsigned at;
        for(at=0;at+4<dn;at++)if(!memcmp(bad+at,"\xb8\x01\x00\xcb",4))break;
        assert(at+4<dn);bad[at+1]=0;f->dll=bad;
        assert(library(f,i,"FIXDLL")==11);assert(f->lib_entries==2 && f->weps==1);
        assert(!h->init_count);
        for(unsigned m=0;m<W16_MODULES_MAX;m++)if(m!=h->state[i].slot)
            assert(!h->loader.modules[m].state && !h->initialized[m] && !h->library_local[m]);
        f->dll=dll;free(bad);assert(library(f,i,"FIXDLL")>=32 && f->lib_entries==4);
    } else if(!strcmp(argv[1],"tasks")) {
        uint16_t a=library(f,i,"FIXDLL");assert(a>=32);h->ops.reap=reap_task;
        unsigned slot=h->state[i].slot;uint16_t usage=h->loader.modules[slot].usage;
        uint32_t blocks=h->globals.live,selectors=h->selectors.used;
        unsigned as;assert(!w16_ldr_find(&h->loader,"FIXDLL",&as));uint16_t dll_usage=h->loader.modules[as].usage;
        w16_host_leave(h);
        for(unsigned n=0;n<32;n++) {
            unsigned child;assert(!w16_host_task(h,image,en,"KEEPER.EXE","","A=B\0",1,&child));assert(child!=i);
            uint16_t owned;assert(!w16_global_alloc(&h->globals,0,4096,h->tasks[child].handle,&owned));
            struct w16_regs *r=&h->tasks[child].regs;
            h->state[child].frame=(struct ciuki_w32_win16_args){.cs=r->cs,.ss=r->ss,.ds=r->ds,.es=r->es,.esp=r->esp,.eip=r->ip,.eflags=r->flags};
            assert(w16_host_enter(h,child));assert(library(f,child,"FIXDLL")==a);w16_host_leave(h);
            h->ui.ops.revoke=revoke;h->ui.callbacks[0]=(struct w16ui_callback){.used=1,.native=123,.owner=h->tasks[child].handle};
            h->locked=h->tasks[child].handle;h->directed=h->locked;
            assert(!w16_host_execute(h,child));assert(h->state[child].exit_code==7);
            assert(!(h->tasks[child].flags&W16_TASK_LIVE));
            assert(!h->locked && !h->directed && !h->binding.native_threads[child] && !h->state[child].tid);
            assert(f->dos_closes==n+1);
            assert(revoked==n+1 && !h->ui.callbacks[0].used);
            assert(h->loader.modules[slot].usage==usage);
            assert(h->loader.modules[as].usage==dll_usage && h->initialized[as]==2);
            assert(h->globals.live==blocks && h->selectors.used==selectors);
        }
        assert(reaped==31);
    } else {
        assert(!strcmp(argv[1],"stack"));uint16_t stack;
        assert(!w16_global_alloc(&h->globals,0,0x20000,h->tasks[i].handle,&stack));assert(!w16_sel_width(&h->selectors,stack,true));
        h->state[i].frame.ss=stack;h->state[i].frame.esp=0x10006;
        uint16_t words[]={h->tasks[i].module,h->tasks[i].dgroup,900,32};
        assert((service(f,h,i,"KERNEL",49,words,4)&65535)==10);
        assert(!strcmp((char *)address(f,h->tasks[i].dgroup,900,11),"KEEPER.EXE"));
        /* cdecl's fixed arguments can fit while its variadic words cross. */
        struct ciuki_w32_win16_args saved=h->state[i].frame,*r=&h->state[i].frame;
        uint16_t ds=h->tasks[i].dgroup;memcpy(address(f,ds,700,3),"%u",3);
        uint32_t p=target(h,"USER",420);r->esp=0xfff4;
        uint8_t *s=address(f,stack,r->esp,14);put(s,2,saved.eip);put(s+2,2,saved.cs);
        put(s+4,4,w16_far(ds,900));put(s+8,4,w16_far(ds,700));put(s+12,2,42);
        r->cs=(uint16_t)(p>>16);r->eip=(uint16_t)p;
        r->event=W32_W16_EXCEPTION;r->vector=13;r->error_code=W16_GP_ERROR_CODE(0xf0);
        int done;assert(!w16_host_event(h,i,&done) && !done);
        assert((r->eax&65535)==2 && r->esp==0xfff8);
        assert(!strcmp((char *)address(f,ds,900,3),"42"));*r=saved;
    }
    dispose(f);free(image);free(dll);free(dep);puts("PASS review1436");return 0;
}
