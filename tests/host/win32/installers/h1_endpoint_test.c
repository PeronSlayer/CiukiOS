/* Native unit test of the actual i386 endpoint's copied records and INF
 * mapping lifetime. No PE execution or replacement installer interpreter.
 * SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include <assert.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include "h1_services.h"
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wmacro-redefined"
#include <ciuki/w32_core.h>
#pragma clang diagnostic pop
struct host_state host;
#define PTR(p) ((uint32_t)(uintptr_t)(p))
#define HEADER(op,a) (struct ciuki_w32_header){1,sizeof(a),op,0}
LONG host_syscall(ULONG n,ULONG a,ULONG b,ULONG c,ULONG d,ULONG e,ULONG f){
    /* The i386 numbers h1_services.c uses, on this native model: read, write, close, ftruncate, munmap,
     * mmap2 (offset in pages) and memfd_create (fx-inst-engines round 3 pagefile sections). */
    ssize_t r;
    if(n==192){
        int flags=(int)d;if(!a)flags=(flags&~0x100000)|MAP_32BIT;
        void *p=mmap((void *)(uintptr_t)a,b,(int)c,flags,(int)e,(off_t)f*4096);
        if(p==(void *)-1)return -errno;
        if((uintptr_t)p>UINT32_MAX-b){munmap(p,b);return -ENOMEM;}
        return (LONG)(uintptr_t)p;
    }
    r=n==3?read((int)a,(void *)(uintptr_t)b,c):n==4?write((int)a,(void *)(uintptr_t)b,c):
      n==6?close((int)a):n==93?ftruncate((int)a,(off_t)b):n==91?munmap((void *)(uintptr_t)a,b):
      n==356?memfd_create((const char *)(uintptr_t)a,(unsigned)b):-1;
    return r<0?-errno:(LONG)r;
}
void W32API RtlInitUnicodeString(UNICODE_STRING *s,const WCHAR *p){
    unsigned n=0;while(p[n])n++;*s=(UNICODE_STRING){n*2,n*2+2,(WCHAR *)p};
}
static void *map(void *o,uint32_t at,uint32_t n,int exact){
    (void)o;int flags=MAP_PRIVATE|MAP_ANONYMOUS|MAP_32BIT;
    if(exact)flags|=MAP_FIXED_NOREPLACE;
    void *p=mmap((void *)(uintptr_t)at,n,PROT_READ|PROT_WRITE,flags,-1,0);
    if(p==(void *)-1)return 0;assert((uintptr_t)p<=UINT32_MAX-n);host.mappings++;return p;
}
static void unmap(void *o,void *p,uint32_t n){(void)o;assert(!munmap(p,n));host.mappings--;}
static void *alloc(void *o,uint32_t n){return map(o,0,n,0);}
static int protect(void *o,void *p,uint32_t n,uint32_t mode){(void)o;return !mprotect(p,n,(int)mode);}
static unsigned provider_opens,provider_closes;
static uint8_t provider[]="trusted builtin";
extern _Thread_local struct w32_teb *w32_model_teb; /* defined by h1_services.c in this build */
static int open_unused(void *o,const char *n,struct w32_file *f){
    (void)o;assert(!strcmp(n,"/trusted/provider.dll"));provider_opens++;
    *f=(struct w32_file){provider,sizeof(provider),provider,0};return 1;
}
static void close_unused(void *o,struct w32_file *f){(void)o;assert(f->cookie==provider);provider_closes++;}
static void call(void *p,uint32_t n){int32_t status=-999;assert(h1_installer_kernel(p,n,&status) && !status);}
static void close_handle(uint32_t handle){
    struct ciuki_w32_object_args a={.action=W32_OBJ_CLOSE,.handle=handle};a.header=HEADER(W32_OBJECT,a);
    call(&a,sizeof(a));assert(!a.error && a.result);
}
static void *exercise(void *fd){
    host.services.alloc=alloc;host.services.free=unmap;host.services.map=map;host.services.unmap=unmap;
    host.services.protect=protect;host.services.open=open_unused;host.services.close=close_unused;
    assert(h1_installer_init(fd));
    {
        struct ciuki_w32_diagnostic a={.kind=1};
        a.header=HEADER(W32_DIAGNOSTIC,a);
        memcpy(a.payload,"heap-release",sizeof("heap-release"));
        call(&a,sizeof(a));
        int32_t status;
        a.pid=1;assert(h1_installer_kernel(&a,sizeof(a),&status) && status==-22);a.pid=0;
        a.payload[0]=1;assert(h1_installer_kernel(&a,sizeof(a),&status) && status==-22);
        memset(a.payload,'x',sizeof(a.payload));
        assert(h1_installer_kernel(&a,sizeof(a),&status) && status==-22);
        a.header.size--;
        assert(h1_installer_kernel(&a,sizeof(a)-1,&status) && status==-22);
        puts("PASS H1 current NTDLL diagnostic record and malformed-record rejection");
    }
    const struct w32_builtin allowed[]={ {.path="/trusted/provider.dll"} };
    h1_installer_providers(allowed,1);
    struct w32_file snapshot;
    const char *refused[]={"/etc/passwd","../../../../etc/passwd","/trusted/other.dll","provider.dll"};
    for(unsigned i=0;i<sizeof(refused)/sizeof(refused[0]);i++)assert(!host.services.open(&host,refused[i],&snapshot));
    assert(!provider_opens);
    assert(host.services.open(&host,"/trusted/./provider.dll",&snapshot));
    host.services.close(&host,&snapshot);assert(provider_opens==1 && provider_closes==1);
    /* fx-oopcom: the image path of a builtin opens the table's host file
     * after the store is renamed; any other name under it does not. */
    struct w32_builtin named[]={ {.name="Provider.dll",.path="/trusted/provider.dll"} };
    h1_installer_providers(named,1);
    h1_installer_builtin_paths(named,1);
    assert(!strcmp(named[0].path,"C:\\System\\Win32\\Provider.dll"));
    assert(host.services.open(&host,"c:\\system\\win32\\PROVIDER.DLL",&snapshot));
    host.services.close(&host,&snapshot);assert(provider_opens==2 && provider_closes==2);
    const char *outside[]={"C:\\System\\Win32\\other.dll","C:\\System\\Win32\\sub\\provider.dll",
                           "C:\\System\\Win32\\..\\provider.dll","C:\\System\\Win32\\","D:\\System\\Win32\\provider.dll"};
    for(unsigned i=0;i<sizeof(outside)/sizeof(outside[0]);i++)assert(!host.services.open(&host,outside[i],&snapshot));
    assert(provider_opens==2);
    puts("PASS fx-oopcom native H1 builtin image paths: C:\\System\\Win32\\<name> opens the trusted host file only");
    /* The VirtualAlloc/Free/Protect/Query path needed by reused cabinet.dll. */
    struct ciuki_w32_vm a={.bytes=8192,.flags=W32_MEM_RESERVE|W32_MEM_COMMIT,.protect=W32_PAGE_READWRITE};
    a.header=HEADER(W32_VM_ALLOC,a);call(&a,sizeof(a));assert(a.address);
    uint32_t base=a.address;memset((void *)(uintptr_t)base,0x5a,8192);
    struct ciuki_w32_query q={.address=base+4096};q.header=HEADER(W32_VM_QUERY,q);call(&q,sizeof(q));
    assert(q.info.base==base && q.info.region_size==8192 && q.info.protect==W32_PAGE_READWRITE);
    a.address=base;a.bytes=8192;a.protect=W32_PAGE_READONLY;a.header=HEADER(W32_VM_PROTECT,a);
    call(&a,sizeof(a));assert(a.old_protect==W32_PAGE_READWRITE);
    assert(*(const uint8_t *)(uintptr_t)base==0x5a);
    a.protect=W32_PAGE_READWRITE;call(&a,sizeof(a));assert(a.old_protect==W32_PAGE_READONLY);
    a.header=HEADER(W32_VM_FREE,a);a.flags=W32_MEM_RELEASE;a.bytes=0;call(&a,sizeof(a));
    call(&q,sizeof(q));assert(q.info.state==W32_MEM_FREE);
    /* fx-inst-engines: the calling thread's stack is committed read/write (SHFOLDER validates its output
     * buffer with IsBadWritePtr, which is VirtualQuery over the stack). A model TEB places the stack. */
    {
        static struct w32_teb fake;
        static uint8_t stack[3*4096] __attribute__((aligned(4096)));
        fake.Tib.StackLimit=stack;fake.Tib.StackBase=stack+sizeof(stack);
        struct w32_teb *saved=w32_model_teb;w32_model_teb=&fake;
        q.address=PTR(stack)+5000;call(&q,sizeof(q));
        assert(q.info.state==W32_MEM_COMMIT && q.info.protect==W32_PAGE_READWRITE &&
               q.info.base==PTR(stack)+4096 && q.info.region_size==2*4096);
        q.address=PTR(stack)+sizeof(stack);call(&q,sizeof(q));assert(q.info.state==W32_MEM_FREE);
        q.address=PTR(stack)-1;call(&q,sizeof(q));assert(q.info.state==W32_MEM_FREE);
        w32_model_teb=saved;
    }
    /* Image pages go through the loader's protect service, not VM_ALLOC.
     * Exercise that route without requiring the confined i386 adapter. */
    void *image=map(&host,0,8192,0);assert(image);
    struct w32_peb_ldr lists={0};
    struct w32_ldr_entry module={.DllBase=image,.SizeOfImage=8192};
    LIST_ENTRY *head=&lists.InLoadOrderModuleList;
    head->Flink=head->Blink=&module.InLoadOrderLinks;
    module.InLoadOrderLinks.Flink=module.InLoadOrderLinks.Blink=head;
    host.peb.Ldr=&lists;
    assert(host.services.protect(&host,image,8192,1));
    q.address=PTR(image)+7;call(&q,sizeof(q));
    assert(q.info.base==PTR(image) && q.info.allocation_base==PTR(image) &&
           q.info.region_size==8192 && q.info.state==W32_MEM_COMMIT &&
           q.info.type==W32_MEM_IMAGE && q.info.protect==W32_PAGE_READONLY);
    const uint32_t protections[]={W32_PAGE_NOACCESS,W32_PAGE_READONLY|W32_PAGE_GUARD,
        W32_PAGE_EXECUTE_READ,W32_PAGE_READONLY|W32_PAGE_NOCACHE,W32_PAGE_READONLY};
    uint32_t previous=W32_PAGE_READONLY;
    for(unsigned i=0;i<sizeof(protections)/sizeof(protections[0]);i++){
        a=(struct ciuki_w32_vm){.address=PTR(image)+7,.bytes=1,.protect=protections[i]};
        a.header=HEADER(W32_VM_PROTECT,a);call(&a,sizeof(a));
        assert(a.old_protect==previous && a.address==PTR(image) && a.bytes==4096);
        call(&q,sizeof(q));assert(q.info.protect==protections[i] && q.info.type==W32_MEM_IMAGE);
        assert(q.info.region_size==(protections[i]==W32_PAGE_READONLY?8192:4096));
        previous=protections[i];
    }
    /* Resource recovery calls the loader service directly. */
    assert(host.services.protect(&host,image,4096,3));call(&q,sizeof(q));
    assert(q.info.protect==W32_PAGE_READWRITE && q.info.region_size==4096);
    q.address=PTR(image)+4096;call(&q,sizeof(q));assert(q.info.protect==W32_PAGE_READONLY);
    host.services.unmap(&host,image,8192);host.peb.Ldr=0;
    call(&q,sizeof(q));assert(q.info.state==W32_MEM_FREE);
    puts("PASS native H1 image live protection NOACCESS GUARD execute modifiers and resource recovery");
    /* setupapi closes the section before reading/parsing the mapped INF. */
    char path[]="C:\\WINDOWS\\TEMP\\endpoint.inf";
    struct ciuki_w32_file_args f={.action=W32_F_OPEN,.path=PTR(path),.access=0x80000000u,.share=7,.disposition=3};
    f.header=HEADER(W32_FILE,f);call(&f,sizeof(f));assert(!f.error && f.path==PTR(path));
    uint32_t file=f.result;
    struct ciuki_w32_section_args s={.kind=W32_SEC_FILE,.file=file,.protect=W32_PAGE_READONLY};
    s.header=HEADER(W32_SECTION,s);call(&s,sizeof(s));assert(!s.error && s.result);
    uint32_t section=s.result;
    struct ciuki_w32_view_args v={.action=W32_VIEW_MAP,.section=section,.access=W32_FILE_MAP_READ};
    v.header=HEADER(W32_VIEW,v);call(&v,sizeof(v));assert(!v.error && v.result);
    uint32_t view=v.result;close_handle(section);close_handle(file);
    const char expected[]="[Version]\r\nSignature=\"$CHICAGO$\"\r\n";
    assert(!memcmp((const void *)(uintptr_t)view,expected,sizeof(expected)-1));
    v.action=W32_VIEW_UNMAP;v.address=view;call(&v,sizeof(v));assert(!v.error && v.result);
    call(&v,sizeof(v));assert(v.error==487);
    assert(!host.mappings);
    puts("PASS native H1 VM records and INF read-only view after section/file close");
    /* fx-inst-engines round 3: a named pagefile section, as Wine's DPLAYX creates its shared block. */
    static const uint16_t name[]={'W','I','N','E','_','D','P','L','A','Y','X','_','F','M',0};
    struct ciuki_w32_section_args ps={.kind=W32_SEC_PAGEFILE,.file=0xffffffffu,.bytes=0x24000,
        .protect=W32_PAGE_READWRITE,.name=PTR(name)};
    ps.header=HEADER(W32_SECTION,ps);call(&ps,sizeof(ps));assert(!ps.error && ps.result);
    uint32_t shared=ps.result;
    ps.result=0;call(&ps,sizeof(ps));assert(ps.error==183 && ps.result && ps.result!=shared);  /* found again */
    uint32_t again=ps.result;
    uint32_t want=0;   /* a free 64 KiB-aligned address for the preferred-address view */
    {void *probe=mmap(0,0x30000,PROT_NONE,MAP_PRIVATE|MAP_ANONYMOUS|MAP_32BIT,-1,0);assert(probe!=(void *)-1);
     want=(PTR(probe)+65535u)&~65535u;munmap(probe,0x30000);}
    struct ciuki_w32_view_args pv={.action=W32_VIEW_MAP,.section=shared,.access=W32_FILE_MAP_WRITE,.address=want};
    pv.header=HEADER(W32_VIEW,pv);call(&pv,sizeof(pv));assert(!pv.error && pv.result==want);
    uint8_t *first=(uint8_t *)(uintptr_t)pv.result;
    for(unsigned i=0;i<0x24000;i++)assert(!first[i]);     /* committed, zero-filled */
    pv.address=want;call(&pv,sizeof(pv));assert(pv.error==487);   /* busy preferred address */
    pv.address=0;pv.section=again;call(&pv,sizeof(pv));assert(!pv.error && pv.result && pv.result!=want);
    uint8_t *second=(uint8_t *)(uintptr_t)pv.result;
    first[0x23fff]=0x5a;assert(second[0x23fff]==0x5a);     /* one memory under both views and handles */
    struct ciuki_w32_view_args cv={.action=W32_VIEW_MAP,.section=again,.access=W32_FILE_MAP_COPY};
    cv.header=HEADER(W32_VIEW,cv);call(&cv,sizeof(cv));assert(!cv.error && cv.result);
    uint8_t *copy=(uint8_t *)(uintptr_t)cv.result;
    assert(copy[0x23fff]==0x5a);copy[0]=1;assert(!first[0]);   /* FILE_MAP_COPY: a private copy */
    close_handle(shared);close_handle(again);
    second[1]=2;assert(first[1]==2);                        /* views keep the section alive */
    struct ciuki_w32_section_args ro={.kind=W32_SEC_PAGEFILE,.file=0xffffffffu,.bytes=4096,.protect=W32_PAGE_READONLY};
    ro.header=HEADER(W32_SECTION,ro);call(&ro,sizeof(ro));assert(!ro.error && ro.result);
    struct ciuki_w32_view_args rv={.action=W32_VIEW_MAP,.section=ro.result,.access=W32_FILE_MAP_WRITE};
    rv.header=HEADER(W32_VIEW,rv);call(&rv,sizeof(rv));assert(rv.error==5);
    close_handle(ro.result);
    struct ciuki_w32_section_args bad={.kind=W32_SEC_PAGEFILE,.file=0xffffffffu,.bytes=4096,.protect=W32_PAGE_READWRITE|0x08000000u};
    bad.header=HEADER(W32_SECTION,bad);call(&bad,sizeof(bad));assert(bad.error==87);   /* SEC_* is KERNEL32's to strip */
    for(unsigned k=0;k<3;k++){
        struct ciuki_w32_view_args u={.action=W32_VIEW_UNMAP,.address=PTR(k==0?first:k==1?second:copy)};
        u.header=HEADER(W32_VIEW,u);call(&u,sizeof(u));assert(!u.error && u.result);
    }
    ps.result=0;call(&ps,sizeof(ps));assert(!ps.error && ps.result);   /* the last view gone: a new section */
    close_handle(ps.result);
    assert(!host.mappings);
    puts("PASS fx-inst-engines native H1 pagefile sections: named, shared views, copy-on-write, 183/487/5/87");
    return 0;
}
int main(int argc,char **argv){
    assert(argc==5);
    /* Frozen records contain 32-bit addresses; keep stack and allocations in
     * that range without running i386 code or bypassing its preflight. */
    size_t bytes=2*1024*1024;void *stack=mmap(0,bytes,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS|MAP_32BIT,-1,0);
    assert(stack!=(void *)-1 && (uintptr_t)stack<=UINT32_MAX-bytes);
    pthread_attr_t attr;pthread_t thread;assert(!pthread_attr_init(&attr));assert(!pthread_attr_setstack(&attr,stack,bytes));
    assert(!pthread_create(&thread,&attr,exercise,argv[4]));assert(!pthread_join(thread,0));
    assert(!pthread_attr_destroy(&attr));assert(!munmap(stack,bytes));return 0;
}
