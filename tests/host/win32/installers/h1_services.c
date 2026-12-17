/* i386 endpoint of the H1 fixture-tree services. Pointers are copied into
 * bounded messages before crossing to the native w32srv/file adapter.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "h1_services.h"
#include <ciuki/w32_core.h>
#define LIMIT (1024u*1024u)
#define PTR(p) ((uint32_t)(uintptr_t)(p))
static int service_fd=-1;
static uint8_t packet[LIMIT];
static uint32_t length;
static int transfer(int write,void *data,uint32_t n){
    uint8_t *p=data;
    while(n){LONG r=host_syscall(write?4:3,(ULONG)service_fd,PTR(p),n,0,0,0);
        if(r==-4)continue;if(r<=0)return 0;p+=r;n-=(uint32_t)r;}
    return 1;
}
static int32_t rpc(uint32_t kind,const void *in,uint32_t n,void *out,uint32_t cap,uint32_t *used){
    uint32_t request[]={0x32494643u,kind,n,cap},reply[2];*used=0;
    if(n>LIMIT || cap>LIMIT || service_fd<0 || !transfer(1,request,sizeof(request)) ||
       !transfer(1,(void *)in,n) || !transfer(0,reply,sizeof(reply)) || reply[1]>cap ||
       !transfer(0,out,reply[1]))return -5;
    *used=reply[1];return (int32_t)reply[0];
}
static int append(uint32_t *field,uint32_t n,int input){
    uint32_t address=*field;if(!address){*field=0;return n==0;}
    if(n>LIMIT-length)return 0;
    *field=length;
    if(input)w32_copy(packet+length,(const void *)(uintptr_t)address,n);
    else w32_fill(packet+length,0,n);
    length+=n;return 1;
}
static int text(uint32_t *field){
    if(!*field)return 1;
    const char *p=(const void *)(uintptr_t)*field;uint32_t n=0;
    while(n<32768 && p[n])n++;
    return n<32768 && append(field,n+1,1);
}
static int32_t record(void *r,uint32_t size);
/* fx-hlrun: a ReadFile/WriteFile larger than one relay packet goes in
 * bounded chunks, as the kernel's W32_F_READ/W32_F_WRITE relay does
 * (src/kernel/proc/win32/files.c, CIUKI_IO_MAX chunks under one VFS
 * transaction): sequential chunks advance the file pointer, positional
 * ones (flags 0x10000) the offset; the call stops at the first error or
 * short transfer and reports the bytes moved. Half-Life's launcher reads a
 * 2.9 MB bitmap from its PAK in one ReadFile. */
#define CHUNK (512u*1024u)
static int32_t chunked(struct ciuki_w32_file_args *a){
    uint64_t at=((uint64_t)a->high<<32)|a->low;uint32_t total=0;int32_t e=0;
    a->error=0;
    do{
        struct ciuki_w32_file_args one=*a;uint32_t n=a->bytes-total;if(n>CHUNK)n=CHUNK;
        one.buffer=a->buffer+total;one.bytes=n;
        if(a->flags&0x10000u){one.low=(uint32_t)(at+total);one.high=(uint32_t)((at+total)>>32);}
        if((e=record(&one,sizeof(one))))break;
        total+=one.result;a->error=one.error;
        if(one.error || one.result<n)break;
    }while(total<a->bytes);
    a->result=total;return e;
}
static int32_t record(void *r,uint32_t size){
    uint32_t buffer=0,bytes=0,offset=0,used=0;
    struct ciuki_w32_header *header=r;
    if(size>128)return -22;
    if(header->operation==W32_FILE && size==sizeof(struct ciuki_w32_file_args)){
        struct ciuki_w32_file_args *a=r;
        if((a->action==W32_F_READ || a->action==W32_F_WRITE) && a->bytes>CHUNK && !a->path && !a->path2)
            return chunked(a);
    }
    w32_copy(packet,r,size);length=size;
    if(header->operation==W32_FILE){
        struct ciuki_w32_file_args *a=(void *)packet;
        if(!text(&a->path) || !text(&a->path2))return -22;
        buffer=a->buffer;bytes=a->bytes;
        if(buffer && bytes){if(!append(&a->buffer,bytes,a->action==W32_F_WRITE || a->action==W32_F_TIMES))return -22;offset=a->buffer;}
    }else if(header->operation==W32_PROCESS){
        struct ciuki_w32_spawn_args *a=(void *)packet;
        if(!text(&a->image) || !text(&a->command) || !text(&a->directory) ||
           (a->environment && !append(&a->environment,a->environment_bytes,1)))return -22;
        /* Startup data is not dereferenced by the native service. fx-hlis5:
         * its STARTF flags and show command travel as one word (bit 31 set),
         * which the service gives the child (RPC 4), as the kernel puts the
         * caller's STARTUPINFO into the child's parameters. */
        uint32_t startup=0;
        if(a->startup){
            const struct ciuki_w32_startup *s=(const void *)(uintptr_t)a->startup;
            startup=0x80000000u|(s->flags&0xffffu)|((s->show&0x7fffu)<<16);
        }
        a->startup=startup;
    }else if(header->operation==W32_WAIT){
        struct ciuki_w32_wait_args *a=(void *)packet;
        if(a->count>64 || (a->count && !append(&a->handles,a->count*4,1)))return -22;
    }else if(header->operation==W32_OBJECT){
        struct ciuki_w32_object_args *a=(void *)packet;
        if(a->name){
            const uint16_t *w=(void *)(uintptr_t)a->name;char name[512];unsigned i=0;
            for(;i<sizeof(name)-1 && w[i];i++){if(w[i]>127)return -22;name[i]=(char)w[i];}
            if(i==sizeof(name)-1)return -22;name[i]=0;a->name=PTR(name);
            if(!text(&a->name))return -22;
        }
    }
    /* Preserve every caller pointer: replies contain offsets, never pointers. */
    uint8_t saved[128];w32_copy(saved,r,size);
    int32_t status=rpc(1,packet,length,packet,LIMIT,&used);
    if(status)return status;
    if(used!=length)return -5;
    w32_copy(r,packet,size);
    if(header->operation==W32_FILE){
        struct ciuki_w32_file_args *a=r,*old=(void *)saved;
        if(buffer && bytes && a->action!=W32_F_WRITE)w32_copy((void *)(uintptr_t)buffer,packet+offset,bytes);
        a->path=old->path;a->path2=old->path2;a->buffer=old->buffer;
    }else if(header->operation==W32_PROCESS){
        struct ciuki_w32_spawn_args *a=r,*old=(void *)saved;
        a->image=old->image;a->command=old->command;a->directory=old->directory;
        a->environment=old->environment;a->startup=old->startup;
    }else if(header->operation==W32_WAIT)((struct ciuki_w32_wait_args *)r)->handles=((struct ciuki_w32_wait_args *)(void *)saved)->handles;
    else if(header->operation==W32_OBJECT)((struct ciuki_w32_object_args *)r)->name=((struct ciuki_w32_object_args *)(void *)saved)->name;
    return 0;
}
/* fx-inst-ikernel: one request of another kind (6: a named-pipe gate call,
 * h1_game.c npipe_gate); the caller holds the adapter's lock. */
int32_t h1_installer_rpc(uint32_t kind,const void *in,uint32_t n,void *out,uint32_t cap,uint32_t *used){
    return rpc(kind,in,n,out,cap,used);
}
uint32_t h1_installer_server(const void *in,uint32_t n,void *out,uint32_t cap,uint32_t *used){
    int32_t e=rpc(2,in,n,out,cap,used);return e<0?1062u:(uint32_t)e;
}
/* fx-xf5 round 3: kind 8, a W32R_HIVE request with the hive's open files:
 * the two Win32 handles (0: none), then the request (host_services.py
 * Session.dispatch, service_bridge.c installer_service_hive). */
static uint8_t hive_packet[8+65536+4096+1021+64];
uint32_t h1_installer_hive(const uint32_t files[2],const void *in,uint32_t n,void *out,uint32_t cap,uint32_t *used){
    if(n>sizeof(hive_packet)-8){*used=0;return 87;}
    w32_copy(hive_packet,files,8);w32_copy(hive_packet+8,in,n);
    int32_t e=rpc(8,hive_packet,n+8,out,cap,used);return e<0?1062u:(uint32_t)e;
}
static struct allocation {uint32_t at,bytes,protect;} regions[512];
/* setupapi's INF parser uses an unnamed, read-only section and keeps the
 * view after NtClose(section). Own the snapshot and the view separately.
 * fx-inst-ikernel: file sections may also be PAGE_READWRITE or
 * PAGE_WRITECOPY, as the kernel's (src/kernel/proc/win32/sections.c, the
 * Microsoft CreateFileMapping/MapViewOfFile contract): InstallShield's
 * self-extractor (PackageForTheWeb) maps its 86 MB package read-write and
 * took the refusal for a full disk. The model keeps a snapshot of the file
 * in this process; a FILE_MAP_WRITE view of a read-write section writes its
 * changed pages back through a duplicate of the file handle (a section
 * references its file, CloseHandle of the file does not end it) at
 * FlushViewOfFile and UnmapViewOfFile; a copy-on-write view never does.
 * A read-write section larger than its file extends the file, as Windows
 * does. Views of one section in one process are not kept coherent with
 * each other (each is a copy); no other process shares them. */
#define SECTION_MAX (256u*1024u*1024u)
static struct {uint8_t *data;uint32_t bytes,handle,file,protect;} sections[128];
static struct {void *data;uint32_t bytes,offset;int section,shared_write;} views[128];
static uint32_t section_generation;
static int32_t file_io(uint32_t handle,uint32_t action,void *data,uint32_t at,uint32_t n,uint32_t *done){
    struct ciuki_w32_file_args f={.header={1,sizeof(f),W32_FILE,0},.action=action,.handle=handle,
        .buffer=PTR(data),.bytes=n,.low=at,.flags=0x10000};
    int32_t e=record(&f,sizeof(f));*done=f.result;
    return e?e:(int32_t)f.error;
}
/* fx-inst-engines round 3: pagefile-backed sections (CreateFileMapping(INVALID_HANDLE_VALUE, ...)), served as the
 * kernel serves them (src/kernel/proc/win32/sections.c w32_section_call/map_view): zero-filled and committed whole,
 * a named one found again by its name (ERROR_ALREADY_EXISTS, 183, with a new handle to the same memory), every
 * view of one section the same pages (shared memory: one memfd mapped MAP_SHARED; FILE_MAP_COPY a private copy of
 * it), FILE_MAP_WRITE only on a read-write section, a busy preferred address ERROR_INVALID_ADDRESS (487) so the
 * caller can retry without one. The reused Wine 10.0 DPLAYX (dlls/dplayx/dplayx_global.c DPLAYX_ConstructData)
 * keeps its lobby data in such a section mapped at 0x50000000; H1 refused it (120) and its DllMain failed.
 * Names are this process's: H1 runs each Win32 process in its own adapter, so two processes do not share one
 * (the kernel's named sections are system-wide). */
#define SHM_MAX 32u
static struct {int fd;uint32_t bytes,refs,protect;uint16_t name[261];} shm[SHM_MAX];
static int shm_section[128]; /* sections[i] is shm[shm_section[i]-1]; 0: a file section */
static int shm_view[128];    /* views[v] maps a pagefile section (no file write-back) */
static int pagefile_name(uint32_t at,uint16_t name[261]){
    const uint16_t *p=(const uint16_t *)(uintptr_t)at;
    for(unsigned i=0;i<=260;i++){name[i]=p[i];if(!p[i])return 0;}
    return 206;
}
static int same_name(const uint16_t *x,const uint16_t *y){
    for(unsigned i=0;i<261;i++){if(x[i]!=y[i])return 0;if(!x[i])return 1;}
    return 1;
}
static void shm_release(unsigned k){
    if(--shm[k].refs)return;
    host_syscall(6,(ULONG)shm[k].fd,0,0,0,0,0);
    shm[k].fd=0;shm[k].bytes=0;shm[k].name[0]=0;
}
static int32_t pagefile_section(struct ciuki_w32_section_args *a){
    uint32_t declared=a->protect&~W32_PAGE_NOCACHE;
    if((declared!=W32_PAGE_READONLY && declared!=W32_PAGE_READWRITE && declared!=W32_PAGE_WRITECOPY &&
        declared!=W32_PAGE_EXECUTE_READ && declared!=W32_PAGE_EXECUTE_READWRITE && declared!=W32_PAGE_EXECUTE_WRITECOPY) ||
       (a->flags&~1u) || !a->bytes){a->error=87;return 0;}
    if(a->bytes>SECTION_MAX){a->error=8;return 0;}
    uint16_t name[261]={0};
    if(a->name){uint32_t e=(uint32_t)pagefile_name(a->name,name);if(e){a->error=e;return 0;}}
    int found=-1;
    for(unsigned k=0;name[0] && k<SHM_MAX;k++)if(shm[k].refs && same_name(shm[k].name,name)){found=(int)k;break;}
    unsigned slot=128;
    for(unsigned i=0;i<128;i++)if(!sections[i].data){slot=i;break;}
    if(slot==128){a->error=8;return 0;}
    if(found<0){
        for(unsigned k=0;k<SHM_MAX;k++)if(!shm[k].refs){found=(int)k;break;}
        if(found<0){a->error=8;return 0;}
        static const char label[]="h1-section";
        LONG fd=host_syscall(356,PTR(label),1 /* MFD_CLOEXEC */,0,0,0,0);
        if(fd<0){a->error=8;return 0;}
        uint32_t n=(a->bytes+4095u)&~4095u;
        if(host_syscall(93,(ULONG)fd,n,0,0,0,0)<0){host_syscall(6,(ULONG)fd,0,0,0,0,0);a->error=8;return 0;}
        shm[found].fd=(int)fd;shm[found].bytes=a->bytes;shm[found].refs=0;shm[found].protect=a->protect;
        w32_copy(shm[found].name,name,sizeof(name));
    }else a->error=183;
    shm[found].refs++;
    /* The section entry keeps no snapshot of its own: data marks the slot in use. */
    sections[slot].data=(uint8_t *)&shm[found];sections[slot].bytes=shm[found].bytes;sections[slot].file=0;
    sections[slot].protect=shm[found].protect;shm_section[slot]=found+1;
    sections[slot].handle=0x50000000u+(++section_generation)*4u;a->result=sections[slot].handle;return 0;
}
/* A view of a pagefile section: its pages, at the preferred address when one is given. */
static void *shm_map(unsigned k,uint32_t address,uint32_t n,uint32_t offset,int prot,int copy){
    ULONG flags=(copy?2u /* MAP_PRIVATE */:1u /* MAP_SHARED */)|0x100000u /* MAP_FIXED_NOREPLACE */;
    for(uint32_t at=address?address:0x01000000u;at<0x70000000u && n<=0x70000000u-at;at+=65536u){
        LONG r=host_syscall(192,at,(n+4095u)&~4095u,(ULONG)prot,flags,(ULONG)shm[k].fd,offset/4096u);
        if((ULONG)r<0xfffff001u)return (void *)(uintptr_t)(ULONG)r;
        if(address)return 0;
    }
    return 0;
}
static int32_t readonly_section(struct ciuki_w32_section_args *a){
    a->error=0;a->result=0;
    if(a->kind==W32_SEC_PAGEFILE)return pagefile_section(a);
    int writable=a->protect==W32_PAGE_READWRITE;
    if(a->kind!=W32_SEC_FILE || a->name ||
       (a->protect!=W32_PAGE_READONLY && !writable && a->protect!=W32_PAGE_WRITECOPY)){a->error=120;return 0;}
    struct ciuki_w32_file_info info;
    struct ciuki_w32_file_args f={.header={1,sizeof(f),W32_FILE,0},.action=W32_F_STAT,.handle=a->file,.buffer=PTR(&info),.bytes=sizeof(info)};
    int32_t e=record(&f,sizeof(f));if(e)return e;if(f.error){a->error=f.error;return 0;}
    uint32_t n=a->bytes?a->bytes:info.size_low;
    /* Only a read-write section may be larger than its file (it grows it). */
    if(info.size_high || !n || (n>info.size_low && !writable) || n>SECTION_MAX){a->error=n>SECTION_MAX?8:87;return 0;}
    uint32_t present=n<info.size_low?n:info.size_low;
    for(unsigned i=0;i<128;i++)if(!sections[i].data){
        uint32_t file=0;
        if(writable){
            struct ciuki_w32_object_args d={.header={1,sizeof(d),W32_OBJECT,0},.action=W32_OBJ_DUPLICATE,
                .handle=a->file,.source=0xffffffffu,.target=0xffffffffu,.flags=2};
            e=record(&d,sizeof(d));if(e)return e;
            if(d.error || !d.result){a->error=d.error?d.error:6;return 0;}
            file=d.result;
        }
        uint8_t *data=host.services.alloc(&host,n);if(!data){a->error=8;return 0;}
        w32_fill(data,0,n);
        for(uint32_t at=0;at<present;){
            uint32_t count=present-at,done=0;if(count>65536)count=65536;
            e=file_io(a->file,W32_F_READ,data+at,at,count,&done);
            if(e || done!=count){host.services.free(&host,data,n);if(e<0)return e;a->error=e?(uint32_t)e:30;return 0;}
            at+=count;
        }
        if(writable && n>info.size_low){   /* the file grows to the section size */
            static const uint8_t zero[4096];
            for(uint32_t at=info.size_low;at<n;){
                uint32_t count=n-at,done=0;if(count>sizeof(zero))count=sizeof(zero);
                e=file_io(file,W32_F_WRITE,(void *)zero,at,count,&done);
                if(e || done!=count){host.services.free(&host,data,n);if(e<0)return e;a->error=e?(uint32_t)e:112;return 0;}
                at+=count;
            }
        }
        sections[i].data=data;sections[i].bytes=n;sections[i].file=file;sections[i].protect=a->protect;
        sections[i].handle=0x50000000u+(++section_generation)*4u;a->result=sections[i].handle;return 0;
    }
    a->error=8;return 0;
}
/* A section lives while its handle or a view names it (Windows: a view
 * references its section, a section its file); then its snapshot and its
 * copy of the file handle go. */
static void section_release(unsigned s){
    if(sections[s].handle)return;
    for(unsigned v=0;v<128;v++)if(views[v].data && views[v].section==(int)s)return;
    if(shm_section[s]){
        shm_release((unsigned)shm_section[s]-1u);
        shm_section[s]=0;sections[s].data=0;return;
    }
    if(sections[s].file){
        struct ciuki_w32_object_args close={.header={1,sizeof(close),W32_OBJECT,0},.action=W32_OBJ_CLOSE,.handle=sections[s].file};
        record(&close,sizeof(close));
    }
    host.services.free(&host,sections[s].data,sections[s].bytes);
    sections[s].data=0;sections[s].file=0;
}
/* The changed pages of a shared writable view go to the file and the snapshot. */
static uint32_t view_sync(unsigned v){
    unsigned s=(unsigned)views[v].section;
    if(!views[v].shared_write || s>=128 || !sections[s].data)return 0;
    uint8_t *mine=views[v].data,*base=sections[s].data+views[v].offset;
    for(uint32_t at=0;at<views[v].bytes;at+=4096){
        uint32_t n=views[v].bytes-at<4096?views[v].bytes-at:4096,done=0;
        int same=1;for(uint32_t k=0;k<n && same;k++)same=mine[at+k]==base[at+k];
        if(same)continue;
        int32_t e=file_io(sections[s].file,W32_F_WRITE,mine+at,views[v].offset+at,n,&done);
        if(e || done!=n)return e>0?(uint32_t)e:29; /* ERROR_WRITE_FAULT */
        w32_copy(base+at,mine+at,n);
    }
    return 0;
}
static int32_t readonly_view(struct ciuki_w32_view_args *a){
    a->error=0;a->result=0;
    if(a->action==W32_VIEW_MAP){
        for(unsigned i=0;i<128;i++)if(sections[i].data && sections[i].handle==a->section){
            uint32_t offset=a->offset_lo,n=a->bytes,access=a->access;
            if(a->offset_hi || (offset&65535u) || offset>=sections[i].bytes || (a->address&65535u)){a->error=87;return 0;}
            if(!n)n=sections[i].bytes-offset;
            if(shm_section[i]){   /* a pagefile section: its own pages (kernel map_view) */
                uint32_t declared=sections[i].protect&~W32_PAGE_NOCACHE;
                int write=(access&W32_FILE_MAP_WRITE)!=0,copy=(access&W32_FILE_MAP_COPY)!=0;
                if(n>sections[i].bytes-offset || !access || (access&~(W32_FILE_MAP_READ|W32_FILE_MAP_WRITE|W32_FILE_MAP_COPY))){a->error=87;return 0;}
                if(write && !copy && declared!=W32_PAGE_READWRITE && declared!=W32_PAGE_EXECUTE_READWRITE){a->error=5;return 0;}
                for(unsigned v=0;v<128;v++)if(!views[v].data){
                    void *p=shm_map((unsigned)shm_section[i]-1u,a->address,n,offset,write||copy?3:1,copy);
                    if(!p){a->error=a->address?487:8;return 0;}
                    views[v].data=p;views[v].bytes=n;views[v].offset=offset;views[v].section=(int)i;
                    views[v].shared_write=0;shm_view[v]=1;
                    a->result=PTR(p);return 0;
                }
                a->error=8;return 0;
            }
            int write=(access&W32_FILE_MAP_WRITE)!=0,copy=(access&W32_FILE_MAP_COPY)!=0;
            /* MapViewOfFile: write access needs a read-write section, a
             * copy-on-write view a read-write or write-copy one. */
            if(n>sections[i].bytes-offset || !access || (access&~(W32_FILE_MAP_READ|W32_FILE_MAP_WRITE|W32_FILE_MAP_COPY)) ||
               (write && !copy && sections[i].protect!=W32_PAGE_READWRITE) ||
               (copy && sections[i].protect==W32_PAGE_READONLY)){a->error=5;return 0;}
            for(unsigned v=0;v<128;v++)if(!views[v].data){
                void *p=host.services.map(&host,a->address,n,a->address!=0);if(!p){a->error=8;return 0;}
                w32_copy(p,sections[i].data+offset,n);
                if(!host.services.protect(&host,p,(n+4095u)&~4095u,write||copy?3:1)){
                    host.services.unmap(&host,p,n);a->error=5;return 0;}
                views[v].data=p;views[v].bytes=n;views[v].offset=offset;views[v].section=(int)i;
                views[v].shared_write=write && !copy;
                a->result=PTR(p);return 0;
            }
            a->error=8;return 0;
        }
        a->error=6;return 0;
    }
    for(unsigned v=0;v<128;v++)if(views[v].data && PTR(views[v].data)==a->address){
        if(a->action!=W32_VIEW_UNMAP && a->action!=W32_VIEW_FLUSH){a->error=87;return 0;}
        uint32_t error=view_sync(v);
        if(a->action==W32_VIEW_UNMAP){
            if(shm_view[v]){host_syscall(91,PTR(views[v].data),(views[v].bytes+4095u)&~4095u,0,0,0,0);shm_view[v]=0;}
            else host.services.unmap(&host,views[v].data,views[v].bytes);
            views[v].data=0;
            if(views[v].section>=0 && views[v].section<128 && sections[views[v].section].data)section_release((unsigned)views[v].section);
        }
        if(error){a->error=error;return 0;}
        a->result=1;return 0;
    }
    a->error=487;return 0;
}
/* Shadow the requested protection, before linux.c adds execute permission
 * to every readable page in game mode (Windows 9x has no NX). A Linux maps
 * query cannot distinguish PAGE_READONLY from PAGE_EXECUTE_READ there.
 * Two bytes per page below the frozen 2 GiB limit: 1 MiB, host-only BSS.
 * Loader protection and resource recovery both use this same service. */
static uint16_t page_protect[CIUKI_W32_LIMIT/4096];
static int (*original_protect)(void *,void *,ULONG,ULONG);
static void (*original_unmap)(void *,void *,ULONG);
static uint32_t windows_protection(uint32_t native){
    return native&4 ? (native&2 ? W32_PAGE_EXECUTE_READWRITE : W32_PAGE_EXECUTE_READ) :
           native&2 ? W32_PAGE_READWRITE : native&1 ? W32_PAGE_READONLY : W32_PAGE_NOACCESS;
}
static void remember_protection(uint32_t base,uint32_t bytes,uint32_t protect){
    uint64_t end=(uint64_t)base+bytes;
    for(uint64_t p=base&~4095u;p<end && p<CIUKI_W32_LIMIT;p+=4096)
        page_protect[p/4096]=(uint16_t)protect;
}
static int tracked_protect(void *o,void *p,ULONG n,ULONG native){
    if(!original_protect(o,p,n,native))return 0;
    remember_protection(PTR(p),n,windows_protection(native));return 1;
}
static void tracked_unmap(void *o,void *p,ULONG n){
    original_unmap(o,p,n);remember_protection(PTR(p),n,0);
}
static int image_query(uint32_t address,struct ciuki_w32_memory_info *out){
    if(address>=CIUKI_W32_LIMIT || !host.peb.Ldr)return 0;
    LIST_ENTRY *head=&host.peb.Ldr->InLoadOrderModuleList;
    for(LIST_ENTRY *link=head->Flink;link!=head;link=link->Flink){
        const struct w32_ldr_entry *m=(const void *)link;
        uint32_t image=PTR(m->DllBase),base=address&~4095u;
        if(address<image || address-image>=m->SizeOfImage)continue;
        uint32_t protect=page_protect[base/4096];if(!protect)return 0;
        uint64_t end=(uint64_t)base+4096,limit=(uint64_t)image+m->SizeOfImage;
        while(end<limit && end<CIUKI_W32_LIMIT && page_protect[end/4096]==protect)end+=4096;
        *out=(struct ciuki_w32_memory_info){base,image,0,(uint32_t)(end-base),W32_MEM_COMMIT,protect,W32_MEM_IMAGE};
        return 1;
    }
    return 0;
}
/* fx-inst-engines: the calling thread's own stack is committed read/write memory. The adapter's
 * query knew only anonymous regions and images, so VirtualQuery of a stack buffer said "free" and
 * IsBadWritePtr(stack buffer) answered TRUE: SHFOLDER.DLL (Inno Setup's _shfoldr.dll) validates its
 * output buffer with it and failed every SHGetFolderPathA with E_INVALIDARG, so Inno could not
 * expand {group} and created no shortcuts. */
#ifdef W32_HOST_MODEL
/* The native (model) builds of this file link neither adapter/model.c nor an i386 TEB: NtCurrentTeb()
 * returns this pointer, null unless a test installs a model TEB (h1_endpoint_test.c). */
_Thread_local struct w32_teb *w32_model_teb;
#endif
static int stack_query(uint32_t address,struct ciuki_w32_memory_info *out){
    const struct w32_teb *teb=NtCurrentTeb();
    if(!teb)return 0;
    const struct w32_tib *tib=&teb->Tib;
    uint32_t low=PTR(tib->StackLimit)&~4095u,high=(PTR(tib->StackBase)+4095u)&~4095u;
    if(!low || high<=low || address<low || address>=high)return 0;
    uint32_t base=address&~4095u;
    *out=(struct ciuki_w32_memory_info){base,low,W32_PAGE_READWRITE,high-base,W32_MEM_COMMIT,W32_PAGE_READWRITE,0x20000};
    return 1;
}
/* fx-inst-ikernel: the committed stack of a thread (h1_game.c; weak here for
 * the fixtures built without it). The kernel's VirtualQuery answers stack
 * pages as committed read-write memory; without this the adapter reported
 * them free, IsBadReadPtr/IsBadWritePtr failed on every automatic object
 * and a Visual C++ 6 runtime's __CxxFrameHandler (InstallShield's ILog.dll)
 * took a thrown exception for corrupt and terminated the process. */
__attribute__((weak)) int h1_game_stack_query(uint32_t address,uint32_t *base,uint32_t *bytes){(void)address;(void)base;(void)bytes;return 0;}
static int memory(void *record,uint32_t op){
    struct ciuki_w32_vm *a=record;
    if(op==W32_VM_QUERY){
        struct ciuki_w32_query *q=record;
        for(unsigned i=0;i<512;i++)if(regions[i].at && q->address>=regions[i].at && q->address-regions[i].at<regions[i].bytes){
            q->info=(struct ciuki_w32_memory_info){regions[i].at,regions[i].at,regions[i].protect,regions[i].bytes,W32_MEM_COMMIT,regions[i].protect,0x20000};return 0;}
        if(image_query(q->address,&q->info))return 0;
        if(stack_query(q->address,&q->info))return 0;
        {uint32_t base,bytes;
         if(h1_game_stack_query(q->address,&base,&bytes)){
            q->info=(struct ciuki_w32_memory_info){base,base,4,bytes,W32_MEM_COMMIT,4,0x20000};return 0;}}
        q->info=(struct ciuki_w32_memory_info){.base=q->address&~4095u,.region_size=4096,.state=0x10000};return 0;
    }
    if(op==W32_VM_ALLOC){
        uint32_t n=(a->bytes+4095u)&~4095u;if(!n || n>0x10000000)return -12;
        for(unsigned i=0;i<512;i++)if(regions[i].at && a->address>=regions[i].at && a->address-regions[i].at<regions[i].bytes){
            if(n>regions[i].bytes-(a->address-regions[i].at))return -22;
            return 0; /* commit an already reserved anonymous view */
        }
        for(unsigned i=0;i<512;i++)if(!regions[i].at){
            void *p=0;
            /* fx-redswin32: MEM_TOP_DOWN takes the highest free granule-aligned range below
             * CIUKI_W32_APP_LIMIT, as the kernel's placement() (proc/win32/memory.c). The ntdll heap
             * (Wine 10.0 heap.c, fx-q3cpu) reserves top-down and the process heap exists before the
             * EXE is mapped; a bottom-up reservation took 0x01000000, the image base of Microsoft's
             * system EXEs (IExpress wextract: DirectX, VB6 and Windows Installer redistributables),
             * and the loader refused them (relocation-base-collision). */
            if(!a->address && (a->flags&W32_MEM_TOP_DOWN)){
                uint32_t span=(n+CIUKI_W32_GRANULARITY-1)&~(CIUKI_W32_GRANULARITY-1);
                for(uint32_t at=(CIUKI_W32_APP_LIMIT-span)&~(CIUKI_W32_GRANULARITY-1);
                    !p && at>=CIUKI_W32_GRANULARITY && span<=CIUKI_W32_APP_LIMIT;at-=CIUKI_W32_GRANULARITY)
                    p=host.services.map(&host,at,n,1);
            }
            if(!p)p=host.services.map(&host,a->address,n,a->address!=0);
            if(!p)return -12;
            regions[i]=(struct allocation){PTR(p),n,a->protect};a->address=PTR(p);return 0;}
        return -12;
    }
    for(unsigned i=0;i<512;i++)if(regions[i].at && a->address>=regions[i].at && a->address-regions[i].at<regions[i].bytes){
        if(op==W32_VM_FREE){
            if(a->flags==W32_MEM_RELEASE){if(a->address!=regions[i].at || a->bytes)return -22;
                host.services.unmap(&host,(void *)(uintptr_t)regions[i].at,regions[i].bytes);regions[i].at=0;}
            else if(a->flags!=0x4000)return -22;
            return 0;
        }
        if(a->bytes>regions[i].bytes-(a->address-regions[i].at))return -22;
        uint32_t prot=a->protect==1?0:a->protect==2?1:a->protect==4?3:a->protect==0x10?4:a->protect==0x20?5:7;
        if(!host.services.protect(&host,(void *)(uintptr_t)a->address,a->bytes,prot))return -22;
        a->old_protect=regions[i].protect;regions[i].protect=a->protect;return 0;
    }
    /* VirtualProtect of image pages, with the live old value (the renderer
     * also makes its own code writable). Preserve Windows-only modifiers. */
    if(op==W32_VM_PROTECT && a->bytes){
        uint32_t base=a->address&~4095u,end=(a->address+a->bytes+4095u)&~4095u;
        uint32_t requested=a->protect&~(W32_PAGE_GUARD|W32_PAGE_NOCACHE),prot;
        switch(requested){
        case W32_PAGE_NOACCESS:prot=0;break;
        case W32_PAGE_READONLY:prot=1;break;
        case W32_PAGE_READWRITE:case W32_PAGE_WRITECOPY:prot=3;break;
        case W32_PAGE_EXECUTE:prot=4;break;
        case W32_PAGE_EXECUTE_READ:prot=5;break;
        case W32_PAGE_EXECUTE_READWRITE:case W32_PAGE_EXECUTE_WRITECOPY:prot=7;break;
        default:return -22;
        }
        if(a->protect&W32_PAGE_GUARD){if(!prot)return -22;prot=0;}
        uint32_t old=base<CIUKI_W32_LIMIT?page_protect[base/4096]:0;
        if(end<=base || !host.services.protect(&host,(void *)(uintptr_t)base,end-base,prot))return -22;
        remember_protection(base,end-base,a->protect);
        a->old_protect=old?old:0x20;a->address=base;a->bytes=end-base;return 0;
    }
    return -22;
}
int h1_installer_kernel(void *r,uint32_t size,int32_t *status){
    struct ciuki_w32_header *h=r;
    if(size<sizeof(*h) || h->size!=size || h->version!=1 || h->reserved){*status=-22;return 1;}
    uint32_t expected=0;
    switch(h->operation){
    case W32_FILE:expected=sizeof(struct ciuki_w32_file_args);break;
    case W32_PROCESS:expected=sizeof(struct ciuki_w32_spawn_args);break;
    case W32_OBJECT:expected=sizeof(struct ciuki_w32_object_args);break;
    case W32_WAIT:expected=sizeof(struct ciuki_w32_wait_args);break;
    case W32_SYSTEM:expected=sizeof(struct ciuki_w32_system_args);break;
    case W32_SECTION:expected=sizeof(struct ciuki_w32_section_args);break;
    case W32_VIEW:expected=sizeof(struct ciuki_w32_view_args);break;
    case W32_VM_QUERY:expected=sizeof(struct ciuki_w32_query);break;
    case W32_VM_ALLOC:case W32_VM_FREE:case W32_VM_PROTECT:expected=sizeof(struct ciuki_w32_vm);break;
    case W32_COUNTER:expected=sizeof(struct ciuki_w32_counter);break;
    case W32_DIAGNOSTIC:expected=sizeof(struct ciuki_w32_diagnostic);break;
    default:break;
    }
    if(expected && size!=expected){*status=-22;return 1;}
    switch(h->operation){
    case W32_DIAGNOSTIC:{
        /* Current PE NTDLL sends its ordinary loader/heap diagnostics
         * through the frozen 240-byte record. This local observation has
         * no RPC pointers or reply payload, and must not become ENOSYS. */
        const struct ciuki_w32_diagnostic *a=r;
        if(a->kind<1 || a->kind>3)return 0; /* binary observers stay unsupported */
        *status=-22;
        if(a->pid || a->tid)return 1;
        int terminated=0;
        for(unsigned i=0;i<sizeof(a->payload);i++){
            unsigned c=a->payload[i];
            if(!c)terminated=1;
            else if(terminated || c<32 || c>126)return 1;
        }
        if(!terminated)return 1;
        if(host.services.diagnostic)
            host.services.diagnostic(&host,"diagnostic","ntdll.dll",(const char *)a->payload);
        *status=0;return 1;}
    case W32_OBJECT:{
        struct ciuki_w32_object_args *a=r;
        for(unsigned i=0;i<128;i++)if(sections[i].data && sections[i].handle && sections[i].handle==a->handle){
            a->error=0;
            if(a->action==W32_OBJ_CLOSE){sections[i].handle=0;section_release(i);a->result=1;}
            else if(a->action==W32_OBJ_QUERY){a->type=W32_OBJ_SECTION;a->result=0;}
            else a->error=120;
            *status=0;return 1;
        }
        *status=record(r,size);return 1;}
    case W32_SECTION:*status=readonly_section(r);return 1;
    case W32_VIEW:*status=readonly_view(r);return 1;
    case W32_FILE:case W32_PROCESS:case W32_WAIT:case W32_SYSTEM:
        *status=record(r,size);return 1;
    case W32_VM_ALLOC:case W32_VM_FREE:case W32_VM_PROTECT:case W32_VM_QUERY:
        *status=memory(r,h->operation);return 1;
    case W32_COUNTER:{
        struct ciuki_w32_counter *a=r;struct {uint32_t sec,nsec;} t={0,0};
        LONG e=host_syscall(265,1,PTR(&t),0,0,0,0);
        a->frequency_lo=1000;a->frequency_hi=0;
        uint64_t value=(uint64_t)t.sec*1000+t.nsec/1000000;
        a->value_lo=(uint32_t)value;a->value_hi=(uint32_t)(value>>32);*status=e;return 1;}
    default:return 0;
    }
}
static int (*original_open)(void *,const char *,struct w32_file *);
static void (*original_close)(void *,struct w32_file *);
static struct {void *data;uint32_t size;} snapshots[128];
/* The trusted builtin table's names and host paths, copied: fx-oopcom
 * renames the store's builtins to their image paths after registration
 * (h1_installer_builtin_paths). */
static const char *provider_name[W32_MAX_MODULES],*provider_path[W32_MAX_MODULES];
static uint32_t provider_count;
void h1_installer_providers(const struct w32_builtin *table,uint32_t count){
    provider_count=0;
    for(uint32_t i=0;i<count && provider_count<W32_MAX_MODULES;i++){
        provider_name[provider_count]=table[i].name;provider_path[provider_count++]=table[i].path;}
}
/* fx-oopcom: the image's loader names a builtin "C:\System\Win32\<name>"
 * (sdk/win32/services/start.c), and GetModuleFileName returns that name.
 * InstallShield 6's IScript.dll retries a script's Win32 call with an "A"
 * suffix (prototype KERNEL32.GetVersionEx) only when the base name of
 * GetModuleFileNameA(module) is kernel32, user32 or gdi32 after the last
 * backslash; the host path ".../build/apps/win32/kernel32.dll" failed that
 * test, and the engine stopped with error 0x80040703 ("failed to find DLL
 * function"), which the image does not do. The store is renamed in the
 * installer modes only; such a name opens the trusted table's host file. */
static const char builtin_directory[]="C:\\System\\Win32\\";
static char ascii_upper(char c){return c>='a' && c<='z'?(char)(c-32):c;}
static int same_builtin_name(const char *a,const char *b){
    unsigned i=0;while(a[i] && ascii_upper(a[i])==ascii_upper(b[i]))i++;return ascii_upper(a[i])==ascii_upper(b[i]);
}
static const char *builtin_leaf(const char *name){
    unsigned i=0;
    for(;builtin_directory[i];i++)if(ascii_upper(name[i])!=ascii_upper(builtin_directory[i]))return 0;
    for(unsigned j=i;name[j];j++)if(name[j]=='\\' || name[j]=='/' || name[j]==':')return 0;
    return name[i]?name+i:0;
}
void h1_installer_builtin_paths(struct w32_builtin *table,uint32_t count){
    static char paths[W32_MAX_MODULES][96];
    for(uint32_t i=0;i<count && i<W32_MAX_MODULES;i++){
        uint32_t n=table[i].name?w32_strlen(table[i].name):0;
        if(!n || n+sizeof(builtin_directory)>sizeof(paths[i]))continue;
        w32_copy(paths[i],builtin_directory,sizeof(builtin_directory)-1);
        w32_copy(paths[i]+sizeof(builtin_directory)-1,table[i].name,n+1);
        table[i].path=paths[i];
    }
}
static int normalized_provider(const char *name,char out[1024]){
    /* Only fully qualified host paths from the trusted builtin table. Do
     * not turn a guest drive-less name into a host working-directory path. */
    if(name[0]!='/')return 0;
    unsigned n=0;out[n++]='/';
    for(unsigned i=1;name[i];){
        while(name[i]=='/' || name[i]=='\\')i++;
        unsigned start=i;while(name[i] && name[i]!='/' && name[i]!='\\')i++;
        unsigned len=i-start;if(!len)break;
        if(len==1 && name[start]=='.')continue;
        if(len==2 && name[start]=='.' && name[start+1]=='.')return 0;
        if(n+len+1>=1024)return 0;
        if(n>1)out[n++]='/';
        for(unsigned j=0;j<len;j++)out[n++]=name[start+j];
    }
    out[n]=0;return 1;
}
static int same_provider(const char *a,const char *b){
    unsigned i=0;while(a[i] && a[i]==b[i])i++;return a[i]==b[i];
}
static int fixture_open(void *o,const char *name,struct w32_file *file){
    char candidate[1024],allowed[1024];
    if(normalized_provider(name,candidate))for(unsigned i=0;i<provider_count;i++){
        if(normalized_provider(provider_path[i],allowed) && same_provider(candidate,allowed))
            return original_open(o,allowed,file);
    }
    const char *leaf=builtin_leaf(name);
    if(leaf)for(unsigned i=0;i<provider_count;i++)
        if(provider_name[i] && same_builtin_name(provider_name[i],leaf) && normalized_provider(provider_path[i],allowed))
            return original_open(o,allowed,file);
    struct ciuki_w32_file_args a={.header={1,sizeof(a),W32_FILE,0},.action=W32_F_OPEN,.path=PTR(name),.access=0x80000000u,.share=7,.disposition=3};
    if(record(&a,sizeof(a)) || a.error)return 0;uint32_t handle=a.result;
    struct ciuki_w32_file_info info;
    a=(struct ciuki_w32_file_args){.header={1,sizeof(a),W32_FILE,0},.action=W32_F_STAT,.handle=handle,.buffer=PTR(&info),.bytes=sizeof(info)};
    int ok=!record(&a,sizeof(a)) && !a.error && (info.size_low | info.size_high);
    uint32_t size=info.size_low;
    /* fx-scinst: an executable with a large appended archive (StarCraft's
     * INSTALL.EXE: a 300 KB PE and a 625 MB MPQ) is copied up to the end of
     * its headers and section data only, the part the loader maps; the kernel
     * builds such an image from its headers and sections too (W32_LDR_HEADERS).
     * The program reads its archive through ordinary file calls. */
    uint8_t head[4096];
    if(ok && (info.size_high || size>256u*1024*1024)){
        a=(struct ciuki_w32_file_args){.header={1,sizeof(a),W32_FILE,0},.action=W32_F_READ,.handle=handle,.buffer=PTR(head),.bytes=sizeof(head)};
        ok=!record(&a,sizeof(a)) && !a.error && a.result==sizeof(head);
        uint32_t pe=ok?w32_u32(head+60):0,extent=0;
        if(ok && pe<=sizeof(head)-24 && w32_u32(head+pe)==0x4550u){
            uint32_t sections=w32_u16(head+pe+6),optional=w32_u16(head+pe+20),table=pe+24+optional;
            extent=w32_u32(head+pe+24+60);   /* SizeOfHeaders */
            for(uint32_t i=0;i<sections && table+i*40+40<=sizeof(head);i++){
                uint32_t end=w32_u32(head+table+i*40+20)+w32_u32(head+table+i*40+16);
                if(end>extent)extent=end;
            }
        }
        ok=ok && extent>=sizeof(head) && extent<=256u*1024*1024;
        size=extent;
    } else if(ok && size>256u*1024*1024) ok=0;
    void *data=ok?host.services.alloc(&host,size):0;
    if(!data)ok=0;
    uint32_t at=0;
    if(ok && size!=info.size_low){w32_copy(data,head,sizeof(head));at=sizeof(head);}
    for(;ok && at<size;){
        uint32_t n=size-at;if(n>65536)n=65536;
        a=(struct ciuki_w32_file_args){.header={1,sizeof(a),W32_FILE,0},.action=W32_F_READ,.handle=handle,.buffer=PTR((uint8_t *)data+at),.bytes=n};
        ok=!record(&a,sizeof(a)) && !a.error && a.result==n;at+=n;
    }
    info.size_low=size;
    struct ciuki_w32_object_args close={.header={1,sizeof(close),W32_OBJECT,0},.action=W32_OBJ_CLOSE,.handle=handle};
    if(record(&close,sizeof(close)) || close.error)ok=0;
    if(ok)for(unsigned i=0;i<128;i++)if(!snapshots[i].data){
        snapshots[i].data=data;snapshots[i].size=info.size_low;
        *file=(struct w32_file){data,info.size_low,data,0};return 1;}
    if(data)host.services.free(&host,data,info.size_low);return 0;
}
static void fixture_close(void *o,struct w32_file *file){
    for(unsigned i=0;i<128;i++)if(snapshots[i].data && snapshots[i].data==file->cookie){
        host.services.free(&host,snapshots[i].data,snapshots[i].size);snapshots[i].data=0;return;}
    original_close(o,file);
}
static WCHAR environment[2048],cwd[778];
void h1_installer_parameters(const char *command){
    static WCHAR line[4096];unsigned n=0;while(command[n] && n<4095){line[n]=(uint8_t)command[n];n++;}line[n]=0;
    RtlInitUnicodeString(&host.parameters.CommandLine,line);
}
int h1_installer_init(const char *fd){
    if(!fd || !*fd)return 0;service_fd=0;
    for(;*fd;fd++){if(*fd<'0' || *fd>'9' || service_fd>6553)return 0;service_fd=service_fd*10+*fd-'0';}
    static const char fixed[]="TEMP=C:\\WINDOWS\\TEMP\0TMP=C:\\WINDOWS\\TEMP\0WINDIR=C:\\WINDOWS\0PATH=C:\\WINDOWS;C:\\WINDOWS\\SYSTEM\0\0";
    /* fx-hlis5: the service may supply the creator's STARTUPINFO flags and
     * show command and a session environment (a profile session's TEMP below
     * Local Settings); otherwise the fixed Windows 98 values above. Asked
     * before the startup cwd, which stays the last startup request. */
    static char supplied[sizeof(environment)/sizeof(environment[0])+8];
    const char *env=fixed;uint32_t env_bytes=sizeof(fixed),used=0;
    if(!rpc(4,0,0,supplied,sizeof(supplied),&used) && used>=8 && used<=sizeof(supplied)){
        const uint8_t *u=(const uint8_t *)supplied;
        host.parameters.WindowFlags=u[0]|(uint32_t)u[1]<<8|(uint32_t)u[2]<<16|(uint32_t)u[3]<<24;
        host.parameters.ShowWindowFlags=u[4]|(uint32_t)u[5]<<8|(uint32_t)u[6]<<16|(uint32_t)u[7]<<24;
        if(used>=10 && !supplied[used-1] && !supplied[used-2]){env=supplied+8;env_bytes=used-8;}
    }
    for(unsigned i=0;i<env_bytes;i++)environment[i]=(uint8_t)env[i];host.parameters.Environment=environment;
    char directory[778];used=0;
    if(rpc(3,0,0,directory,sizeof(directory),&used) || !used || used>sizeof(directory) || directory[used-1])return 0;
    for(unsigned i=0;i<used;i++)cwd[i]=(uint8_t)directory[i];
    RtlInitUnicodeString(&host.parameters.CurrentDirectory.DosPath,cwd);
    original_open=host.services.open;original_close=host.services.close;
    host.services.open=fixture_open;host.services.close=fixture_close;
    original_protect=host.services.protect;original_unmap=host.services.unmap;
    host.services.protect=tracked_protect;host.services.unmap=tracked_unmap;return 1;
}
/* fx-bc-w32q round 3: one desktop clipboard request, answered by the native
 * service's clipboard store (service_bridge.c installer_service_clip). */
int32_t h1_installer_clip(const void *in,uint32_t n,void *out,uint32_t cap,uint32_t *used){
    return rpc(5,in,n,out,cap,used);
}
