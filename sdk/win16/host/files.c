/* Win16 OpenFile and LZEXPAND over the single P3 DOS file backend.
 * SZDD algorithm facts: Microsoft COMPRESS format, libmspack szdd.h/lzssd.c.
 * Authored implementation; no upstream implementation copied.
 * SPDX-License-Identifier: MIT */
#include "host.h"
static const uint8_t szdd_magic[]={0x53,0x5a,0x44,0x44,0x88,0xf0,0x27,0x33};
static int is_szdd(const uint8_t *data,unsigned n) {
    if(n<14 || data[8]!='A')return 0;
    for(unsigned i=0;i<sizeof(szdd_magic);i++)if(data[i]!=szdd_magic[i])return 0;
    return 1;
}
static int transfer(struct w16_host *h,uint32_t p,void *data,uint32_t n,int write) {
    uint32_t linear;
    if(w16_linear32(&h->selectors,(struct w16_address32){p&65535,(uint16_t)(p>>16),0},n,write!=0,&linear) ||
       !h->ops.probe(h->cookie,linear,n,write))return 0;
    void *bytes=h->memory->pointer(h->memory_cookie,linear,n);if(!bytes)return 0;
    if(write)w16_copy(bytes,data,n);else w16_copy(data,bytes,n);return 1;
}
static int32_t dos(struct w16_host *h,unsigned i,uint16_t ax,uint16_t bx,uint16_t cx,uint16_t dx,uint16_t ds) {
    if(!h->ops.dos)return -1;
    struct ciuki_w32_win16_args r={.eax=ax,.ebx=bx,.ecx=cx,.edx=dx,.ds=ds};
    uint32_t e=h->ops.dos(h->cookie,&h->tasks[i],&r);
    if(e || (r.eflags&1))return -1;
    /* fx-wormsinst: a read or write never transfers more than was asked.
     * A backend that reports a larger count (a failing device, a transport
     * fault) is an error here, never a length the callers trust. */
    if(((ax>>8)==0x3f || (ax>>8)==0x40) && (r.eax&65535)>cx)return -1;
    return (ax>>8)==0x42?(int32_t)((r.edx&65535)<<16|(r.eax&65535)):(int32_t)(r.eax&65535);
}
static int32_t seek(struct w16_host *h,unsigned i,uint16_t fd,int32_t off,unsigned origin) {
    return dos(h,i,(uint16_t)(0x4200|origin),fd,(uint16_t)((uint32_t)off>>16),(uint16_t)off,0);
}
/* INT 21h with every register the DOS backend reads (DS:SI/ES:DI). */
static uint32_t dos_call(struct w16_host *h,unsigned i,struct ciuki_w32_win16_args *r) {
    if(!h->ops.dos)return 1;
    uint32_t e=h->ops.dos(h->cookie,&h->tasks[i],r);
    return e?e:(r->eflags&1)?(r->eax&65535):0;
}
struct dos_probe {struct w16_host *h;unsigned task;uint16_t buffer;uint8_t *bytes;uint32_t error;};
/* An existing file (DOS 4300h, not a directory) named by its DOS TRUENAME
 * (INT 21h 60h), as GetFullPathName/SearchPath give it to Wine's OpenFile16. */
static int dos_probe(void *p,const char *candidate,char *out,uint32_t cap) {
    struct dos_probe *d=p;unsigned n=0;
    while(candidate[n] && n<127){d->bytes[n]=(uint8_t)candidate[n];n++;}
    if(candidate[n])return 0;
    d->bytes[n]=0;
    struct ciuki_w32_win16_args r={.eax=0x4300,.ds=d->buffer};
    uint32_t e=dos_call(d->h,d->task,&r);
    if(e){d->error=e;return 0;}
    if(r.ecx&0x10){d->error=2;return 0;}
    r=(struct ciuki_w32_win16_args){.eax=0x6000,.ds=d->buffer,.es=d->buffer,.edi=256};
    if(dos_call(d->h,d->task,&r)){w16_copy(out,candidate,n+1<cap?n+1:cap);out[cap-1]=0;return 1;}
    unsigned m=0;while(m+1<cap && m<127 && d->bytes[256+m]){out[m]=(char)d->bytes[256+m];m++;}
    out[m]=0;return 1;
}
/* The task's directories for w16_search: its executable, the Windows and
 * system directories (KERNEL32) and PATH from the task's environment. */
void w16_host_search_context(struct w16_host *h,unsigned i,char windows[W16_MODULE_PATH],char system[W16_MODULE_PATH],
                             const char **application,const char **path) {
    windows[0]=system[0]=0;*application=0;*path=0;
    uintptr_t w=h->ops.resolve(h->cookie,"kernel32.dll","GetWindowsDirectoryA"),y=h->ops.resolve(h->cookie,"kernel32.dll","GetSystemDirectoryA");
    typedef uint32_t (W32API *dir_fn)(char *,uint32_t);
    if(w && ((dir_fn)w)(windows,W16_MODULE_PATH)>=W16_MODULE_PATH)windows[0]=0;
    if(y && ((dir_fn)y)(system,W16_MODULE_PATH)>=W16_MODULE_PATH)system[0]=0;
    if(i>=W16_TASKS_MAX || !(h->tasks[i].flags&W16_TASK_LIVE))return;
    const struct w16_module *m=&h->loader.modules[h->state[i].slot];
    if(m->state)*application=m->path;
    uint32_t bytes;const char *env=h->state[i].env_block?(const char *)w16_global_pointer(&h->globals,h->state[i].env_block,&bytes):0;
    for(uint32_t at=0;env && at<bytes && env[at];) {
        if(at+5<bytes && (env[at]=='P' || env[at]=='p') && (env[at+1]=='A' || env[at+1]=='a') &&
           (env[at+2]=='T' || env[at+2]=='t') && (env[at+3]=='H' || env[at+3]=='h') && env[at+4]=='='){*path=env+at+5;break;}
        while(at<bytes && env[at])at++;
        at++;
    }
}
/* KERNEL.74 OpenFile (Windows 3.1 SDK; Wine 10.0 krnl386.exe16/file.c
 * OpenFile16): OF_PARSE (100h) only fills the OFSTRUCT; OF_CREATE (1000h)
 * creates; otherwise a name without a path (or any name with OF_SEARCH,
 * 400h, after the name as given) is looked for in the Windows 3.1 order,
 * and szPathName receives the fully qualified file. OF_DELETE (200h)
 * deletes and returns 1. OF_EXIST (4000h) closes the file and returns its
 * handle, as Windows and Wine do; Reserved1/Reserved2 receive the file's
 * DOS date and time; nErrCode is the DOS error of a failure. */
int32_t w16_host_openfile(struct w16_host *h,unsigned i,uint32_t name,uint32_t of,unsigned mode) {
    uint8_t record[136]={136};char path[128],found[128];
    if(mode&0x8000) {if(!transfer(h,of,record,sizeof(record),0))return -1;w16_copy(path,record+8,128);}
    else {
        unsigned n;for(n=0;n<128;n++) {if(!transfer(h,name+n,path+n,1,0))return -1;if(!path[n])break;}
        if(n==128)return -1;
    }
    path[127]=0;w16_copy(record+8,path,128);record[0]=136;record[1]=1;record[2]=record[3]=0;
    /* Validate the complete output before any filesystem mutation. */
    if(!transfer(h,of,record,sizeof(record),1))return -1;
    uint16_t buffer;if(w16_global_alloc(&h->globals,0,4096,0,&buffer))return -1;
    uint32_t size;uint8_t *bytes=w16_global_pointer(&h->globals,buffer,&size);
    if(!bytes || size<512){w16_global_free(&h->globals,buffer);return -1;}
    struct dos_probe probe={h,i,buffer,bytes,2};
    int32_t fd=-1;uint32_t error=2;found[0]=0;
    unsigned directory=0,base=0;for(unsigned n=0;path[n];n++)if(path[n]=='\\' || path[n]=='/' || path[n]==':'){directory=1;base=n+1;}
    if(mode&0x1100) {
        /* OF_PARSE and OF_CREATE qualify the name without a search. */
        w16_copy(bytes,path,128);
        struct ciuki_w32_win16_args r={.eax=0x6000,.ds=buffer,.es=buffer,.edi=256};
        if(!dos_call(h,i,&r)){unsigned m=0;while(m<127 && bytes[256+m]){found[m]=(char)bytes[256+m];m++;}found[m]=0;}
        else w16_copy(found,path,128);
        if(mode&0x100){w16_copy(record+8,found,128);transfer(h,of,record,sizeof(record),1);w16_global_free(&h->globals,buffer);return 0;}
    } else {
        char windows[W16_MODULE_PATH],system[W16_MODULE_PATH];const char *application,*search;
        w16_host_search_context(h,i,windows,system,&application,&search);
        int ok=directory?dos_probe(&probe,path,found,sizeof(found)):0;
        if(!ok && (!directory || (mode&0x400)))
            ok=(int)w16_search(path+base,0,application,windows,system,search,dos_probe,&probe,found,sizeof(found));
        if(!ok){error=probe.error?probe.error:2;goto failed;}
    }
    w16_copy(record+8,found,128);w16_copy(bytes,found,128);
    if(mode&0x200) {
        struct ciuki_w32_win16_args r={.eax=0x4100,.ds=buffer};
        if((error=dos_call(h,i,&r)))goto failed;
        fd=1;goto done;
    }
    {
        struct ciuki_w32_win16_args r={.eax=(uint16_t)((mode&0x1000)?0x3c00:0x3d00|(mode&0x73)),.ds=buffer};
        if((error=dos_call(h,i,&r)))goto failed;
        fd=(int32_t)(r.eax&65535);
        struct ciuki_w32_win16_args t={.eax=0x5700,.ebx=(uint16_t)fd};
        if(!dos_call(h,i,&t)){w16_put16(record+4,(uint16_t)t.edx);w16_put16(record+6,(uint16_t)t.ecx);}
        if(mode&0x4000)dos(h,i,0x3e00,(uint16_t)fd,0,0,0);
    }
    goto done;
failed:
    fd=-1;w16_put16(record+2,(uint16_t)(error?error:2));
done:
    transfer(h,of,record,sizeof(record),1);w16_global_free(&h->globals,buffer);return fd;
}
struct lz_file {uint8_t *data;uint32_t size,position;uint16_t raw,owner;};
static int32_t init(struct w16_host *h,unsigned task,uint16_t fd) {
    uint16_t buffer;if(w16_global_alloc(&h->globals,0,8192,0,&buffer))return -5;
    uint32_t bytes;uint8_t *in=w16_global_pointer(&h->globals,buffer,&bytes);
    int32_t result=-1;
    if(!in || bytes<8192){w16_global_free(&h->globals,buffer);return -5;}
    if(seek(h,task,fd,0,0)<0)goto done;
    int32_t n=dos(h,task,0x3f00,fd,14,0,buffer);
    if(n<0 || seek(h,task,fd,0,0)<0)goto done;
    unsigned k=0;while(k<8 && k<(unsigned)n && in[k]==szdd_magic[k])k++;
    if(k!=8){result=fd;goto done;}
    if(n<14){result=-3;goto done;}
    if(in[8]!='A'){result=-8;goto done;}
    uint32_t size=(uint32_t)in[10]|(uint32_t)in[11]<<8|(uint32_t)in[12]<<16|(uint32_t)in[13]<<24;
    if(size>64u*1024u*1024u){result=-5;goto done;}
    unsigned slot;for(slot=0;slot<16;slot++)if(!h->lz[slot])break;
    if(slot==16){result=-5;goto done;}
    struct lz_file *f=h->memory->meta_alloc(h->memory_cookie,sizeof(*f));if(!f){result=-5;goto done;}
    f->data=h->memory->meta_alloc(h->memory_cookie,size?size:1);
    if(!f->data){h->memory->meta_free(h->memory_cookie,f);result=-5;goto done;}
    uint8_t *window=in+4096;for(unsigned j=0;j<4096;j++)window[j]=' ';
    unsigned window_at=4096-16,at=0,available=0,mask=0,control=0;uint32_t out=0;
    if(seek(h,task,fd,14,0)<0)goto bad;
    while(out<size) {
        unsigned token=0,need=mask?((control&mask)?1:2):1;
        for(unsigned j=0;j<need;j++) {
            if(at==available) {
                int32_t got=dos(h,task,0x3f00,fd,4096,0,buffer);
                if(got<=0)goto bad;at=0;available=(unsigned)got;
            }
            token|=(unsigned)in[at++]<<(8*j);
        }
        if(!mask){control=token;mask=1;continue;}
        if(control&mask){uint8_t c=(uint8_t)token;f->data[out++]=window[window_at]=c;window_at=(window_at+1)&4095;}
        else {
            unsigned source=(token&255)|((token>>4)&0xf00),length=((token>>8)&15)+3;
            if(length>size-out)goto bad;
            while(length--){uint8_t c=window[source];source=(source+1)&4095;f->data[out++]=window[window_at]=c;window_at=(window_at+1)&4095;}
        }
        mask=(mask<<1)&255;
    }
    f->size=size;f->position=0;f->raw=fd;f->owner=h->tasks[task].handle;h->lz[slot]=f;result=0x400+(int32_t)slot;goto done;
bad:
    h->memory->meta_free(h->memory_cookie,f->data);h->memory->meta_free(h->memory_cookie,f);result=-3;
done:
    w16_global_free(&h->globals,buffer);return result;
}
static struct lz_file *file(struct w16_host *h,unsigned task,uint16_t fd) {
    if(fd<0x400 || fd>=0x410)return 0;
    struct lz_file *f=h->lz[fd-0x400];return f && f->owner==h->tasks[task].handle?f:0;
}
static void close_file(struct w16_host *h,unsigned task,uint16_t fd,int raw) {
    struct lz_file *f=file(h,task,fd);
    if(f) {if(raw)dos(h,task,0x3e00,f->raw,0,0,0);h->memory->meta_free(h->memory_cookie,f->data);
        h->memory->meta_free(h->memory_cookie,f);h->lz[fd-0x400]=0;}
    else if(raw && fd<0x400)dos(h,task,0x3e00,fd,0,0,0);
}
void w16_host_lz_destroy(struct w16_host *h) {
    for(unsigned i=0;i<16;i++)if(h->lz[i]) {struct lz_file *f=h->lz[i];
        h->memory->meta_free(h->memory_cookie,f->data);h->memory->meta_free(h->memory_cookie,f);h->lz[i]=0;}
}
void w16_host_lz_close_task(struct w16_host *h,unsigned task) {
    for(unsigned i=0;i<16;i++)if(file(h,task,(uint16_t)(0x400+i)))
        close_file(h,task,(uint16_t)(0x400+i),1);
}
static int32_t read_file(struct w16_host *h,unsigned task,uint16_t fd,uint32_t pointer,unsigned count) {
    struct lz_file *f=file(h,task,fd);
    if(fd>=0x400 && !f)return -1;
    if(!f)return dos(h,task,0x3f00,fd,(uint16_t)count,(uint16_t)pointer,(uint16_t)(pointer>>16));
    unsigned n=f->position<f->size?f->size-f->position:0;if(n>count)n=count;
    if(n && !transfer(h,pointer,f->data+f->position,n,1))return -7;f->position+=n;return (int32_t)n;
}
uint32_t w16_host_lz(struct w16_host *h,unsigned task,unsigned op,const uint32_t *a) {
    uint16_t fd=(uint16_t)a[0];struct lz_file *f=file(h,task,fd);
    switch(op) {
    case 7:return 1;
    case 9:return 0;
    case 2: {int32_t raw=w16_host_openfile(h,task,a[0],a[1],a[2]);
        if(raw<0 || (a[2]&3) || (a[2]&0x7300))return (uint32_t)raw;
        int32_t out=init(h,task,(uint16_t)raw);if(out<0)dos(h,task,0x3e00,(uint16_t)raw,0,0,0);return (uint32_t)out;}
    case 3:return (uint32_t)init(h,task,fd);
    case 6:close_file(h,task,fd,1);return 0;
    case 5:return (uint32_t)read_file(h,task,fd,a[1],a[2]);
    case 4: {
        if(a[2]>2)return (uint32_t)-7;
        if(fd>=0x400 && !f)return (uint32_t)-1;
        if(!f)return (uint32_t)seek(h,task,fd,(int32_t)a[1],a[2]);
        int64_t pos=(int32_t)a[1]+(int64_t)(a[2]==2?f->size:a[2]==1?f->position:0);
        if(pos<0 || pos>INT32_MAX)return (uint32_t)-7;return f->position=(uint32_t)pos;
    }
    case 1:case 8: {
        int32_t source=fd;int owned=0;
        if(fd<0x400) {source=init(h,task,fd);if(source<0)return (uint32_t)source;owned=source!=fd;}
        uint16_t buffer;if(w16_global_alloc(&h->globals,0,4096,0,&buffer)){if(owned)close_file(h,task,(uint16_t)source,0);return (uint32_t)-5;}
        int32_t total=0,n;
        while((n=read_file(h,task,(uint16_t)source,w16_far(buffer,0),4096))>0) {
            if(dos(h,task,0x4000,(uint16_t)a[1],(uint16_t)n,0,buffer)!=n){n=-4;break;}
            if(total>INT32_MAX-n){n=-7;break;}total+=n;
        }
        w16_global_free(&h->globals,buffer);if(owned)close_file(h,task,(uint16_t)source,0);
        return (uint32_t)(n<0?n:total);
    }
    case 10: {
        char path[128];unsigned n;for(n=0;n<128;n++) {if(!transfer(h,a[0]+n,path+n,1,0))return (uint32_t)-7;if(!path[n])break;}
        if(n==128)return (uint32_t)-7;
        uint16_t buffer;if(w16_global_alloc(&h->globals,0,4096,0,&buffer))return (uint32_t)-5;
        uint32_t bytes;uint8_t *data=w16_global_pointer(&h->globals,buffer,&bytes);
        if(!data || bytes<512){w16_global_free(&h->globals,buffer);return (uint32_t)-5;}
        w16_copy(data,path,n+1);
        int32_t raw=dos(h,task,0x3d00,0,0,0,buffer),got=-1;
        if(raw>=0){got=dos(h,task,0x3f00,(uint16_t)raw,14,256,buffer);dos(h,task,0x3e00,(uint16_t)raw,0,0,0);}
        if(got==14 && is_szdd(data+256,14) && n && path[n-1]=='_' && data[265])path[n-1]=(char)data[265];
        w16_global_free(&h->globals,buffer);if(raw<0 || got<0)return (uint32_t)-7;
        return transfer(h,a[1],path,n+1,1)?1:(uint32_t)-7;
    }
    default:return (uint32_t)-7;
    }
}
