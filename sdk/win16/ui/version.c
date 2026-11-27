/* NE version resources use ANSI keys and byte lengths, with 4-byte
 * alignment relative to the resource. SPDX-License-Identifier: MIT */
#include "internal.h"
static uint16_t u16(const uint8_t *p){return p[0]|(uint16_t)p[1]<<8;}
static uint32_t u32(const uint8_t *p){return u16(p)|(uint32_t)u16(p+2)<<16;}
static int range(uint32_t p,uint32_t n,uint32_t size){return p<=size && n<=size-p;}
static int resource_name(const uint8_t *b,uint32_t table,uint32_t end,unsigned field,unsigned number,const char *name) {
    if(!name)return field==(number|0x8000);
    if(field&0x8000 || !range(table,field+1,end))return 0;
    uint32_t p=table+field,n=b[p++];if(!range(p,n,end))return 0;
    for(unsigned i=0;i<n;i++) {
        unsigned a=b[p+i],c=(uint8_t)name[i];if(!c)return 0;
        if(a>='a' && a<='z')a-=32;if(c>='a' && c<='z')c-=32;if(a!=c)return 0;
    }
    return !name[n];
}
static int ne_resource(const uint8_t *b,uint32_t size,unsigned type,const char *type_name,unsigned id,const char *id_name,const uint8_t **data,uint32_t *bytes) {
    if(!b || !data || !bytes || size<64 || u16(b)!=0x5a4d)return 0;
    uint32_t ne=u32(b+60);
    if(!range(ne,64,size) || u16(b+ne)!=0x454e)return 0;
    uint32_t start=u16(b+ne+36),end=u16(b+ne+38);
    if(start<64 || end<start || end-start<2 || !range(ne,end,size))return 0;
    uint32_t p=ne+start,limit=ne+end,shift=u16(b+p);p+=2;
    if(shift>16 || type>0x7fff || id>0x7fff)return 0;
    while(range(p,2,limit)) {
        unsigned t=u16(b+p);if(!t)return 0;
        if(!range(p,8,limit))return 0;
        unsigned count=u16(b+p+2);p+=8;
        if(count>(limit-p)/12)return 0;
        for(unsigned i=0;i<count;i++,p+=12)if(resource_name(b,ne+start,limit,t,type,type_name) && resource_name(b,ne+start,limit,u16(b+p+6),id,id_name)) {
            uint32_t offset=(uint32_t)u16(b+p)<<shift,n=(uint32_t)u16(b+p+2)<<shift;
            if(!range(offset,n,size))return 0;
            *data=b+offset;*bytes=n;return 1;
        }
    }
    return 0;
}
int w16ui_ne_resource(const uint8_t *b,uint32_t size,unsigned type,unsigned id,const uint8_t **data,uint32_t *bytes) {
    return ne_resource(b,size,type,0,id,0,data,bytes);
}
struct block {uint32_t end,value,children;uint16_t length;};
static int block(const uint8_t *b,uint32_t p,uint32_t end,struct block *out) {
    if(!range(p,5,end))return 0;
    unsigned size=u16(b+p),value=u16(b+p+2);
    if(size<5 || !range(p,size,end))return 0;
    end=p+size;p+=4;
    while(p<end && b[p])p++;
    if(p==end)return 0;
    p=(p+4)&~3u;
    if(!range(p,value,end))return 0;
    *out=(struct block){end,p,(p+value+3)&~3u,(uint16_t)value};return 1;
}
static unsigned lower(unsigned c){return c>='A' && c<='Z'?c+32:c;}
static void put16(uint8_t *p,unsigned v){p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8);}
/* A PE Unicode tree is converted as a whole, so VerQueryValue returns a
 * pointer inside the original guest block, never a native scratch pointer. */
static int pe_block(const uint8_t *in,unsigned p,unsigned end,uint8_t *out,unsigned cap,
                    unsigned *at,unsigned depth) {
    if(depth==32 || !range(p,8,end))return 0;
    unsigned bytes=u16(in+p),length=u16(in+p+2),type=u16(in+p+4),start=*at;
    if(bytes<8 || !range(p,bytes,end) || type>1 || !range(start,4,cap))return 0;
    end=p+bytes;p+=6;*at+=4;
    while(range(p,2,end)) {
        uint16_t c=u16(in+p);p+=2;
        if(*at>=cap)return 0;out[(*at)++]=w16ui_ansi(c);if(!c)break;
    }
    if(p<2 || u16(in+p-2))return 0;
    p=(p+3)&~3u;*at=(*at+3)&~3u;
    unsigned value_bytes=type?length*2:length;
    if(!range(p,value_bytes,end) || !range(*at,length,cap))return 0;
    if(type)for(unsigned i=0;i<length;i++)out[(*at)++]=w16ui_ansi(u16(in+p+i*2));
    else for(unsigned i=0;i<length;i++)out[(*at)++]=in[p+i];
    p=(p+value_bytes+3)&~3u;
    while(p<end) {
        if(end-p<8) {for(unsigned i=p;i<end;i++)if(in[i])return 0;break;}
        *at=(*at+3)&~3u;
        unsigned child=u16(in+p);
        if(!child || !pe_block(in,p,end,out,cap,at,depth+1))return 0;
        p=(p+child+3)&~3u;
    }
    if(*at-start>65535 || *at>cap)return 0;
    put16(out+start,*at-start);put16(out+start+2,length);return 1;
}
int w16ui_version_ansi(const uint8_t *input,uint32_t size,uint8_t *out,uint32_t cap,uint32_t *bytes) {
    unsigned at=0;
    if(out)for(uint32_t i=0;i<cap;i++)out[i]=0;
    if(!input || !out || !bytes || size<8 || u16(input)>size || !pe_block(input,0,u16(input),out,cap,&at,0))return 0;
    *bytes=at;return 1;
}
static int key(const uint8_t *b,uint32_t p,uint32_t end,const char *path,uint32_t n) {
    if(!range(p,n+1,end) || b[p+n])return 0;
    for(unsigned i=0;i<n;i++)if(lower(b[p+i])!=lower((uint8_t)path[i]))return 0;
    return 1;
}
int w16ui_version_query(const uint8_t *b,uint32_t size,const char *path,uint32_t *offset,uint16_t *length) {
    if(!b || !path || !offset || !length)return 0;
    struct block current;
    if(!block(b,0,size,&current))return 0;
    unsigned levels=0;
    while(*path) {
        if(*path=='\\'){path++;continue;}
        if(++levels>32)return 0;
        const char *part=path;while(*path && *path!='\\')path++;
        uint32_t n=(uint32_t)(path-part),p=current.children;int found=0;
        while(p<current.end) {
            struct block child;
            if(!block(b,p,current.end,&child))return 0;
            if(key(b,p+4,child.value,part,n)){current=child;found=1;break;}
            p=(child.end+3)&~3u;
        }
        if(!found)return 0;
    }
    *offset=current.value;*length=current.length;return 1;
}
/* fx-bc-w16c round 4, lead decision: VER answers for the 16-bit system
 * modules this host provides as builtins (tasks.c `modules`, those Windows
 * 98 installs as files in SYSTEM) with the Windows 98 Second Edition file
 * version 4.10.2222 (Microsoft KB 206071: Windows 98 SE files carry
 * 4.10.2222). No stub file exists on the image: while SYSTEM has no file of
 * that name, GetFileVersionInfo reports this block, VerFindFile reports
 * SYSTEM as the current directory, and VerInstallFile compares the source
 * with it as Wine's VerInstallFileA compares two files (VIF_MISMATCH |
 * VIF_SRCOLD, temporary copy kept in the destination with VIF_TEMPFILE),
 * so a Windows 3.1 setup keeps the newer installed module as on Windows 98.
 * DDEML, OLECLI/OLESVR and WINMEM32 are not answered: no builtin of those
 * names exists, so their files must still be installed. */
static const struct {const char *file;uint8_t type,subtype;} system16[]={
    {"KRNL386.EXE",2,0},{"USER.EXE",2,0},{"GDI.EXE",2,0},{"SHELL.DLL",2,0},{"COMMDLG.DLL",2,0},
    {"MMSYSTEM.DLL",2,0},{"VER.DLL",2,0},{"TOOLHELP.DLL",2,0},{"LZEXPAND.DLL",2,0},
    {"SOUND.DRV",3,9},{"KEYBOARD.DRV",3,2}};
#define W16_SYSTEM_VERSION_MS 0x0004000Au   /* 4.10 */
#define W16_SYSTEM_VERSION_LS 0x000008AEu   /* 0.2222 */
static int same(const char *a,const char *b,unsigned n) {
    for(unsigned i=0;i<n;i++){unsigned x=(uint8_t)a[i],y=(uint8_t)b[i];if(x>='a' && x<='z')x-=32;if(y>='a' && y<='z')y-=32;if(x!=y)return 0;if(!x)return 1;}
    return 1;
}
static unsigned length(const char *p){unsigned n=0;while(p[n])n++;return n;}
static int system_directory(struct w16ui *c,char out[260]) {
    uintptr_t f=c->ops.resolve?c->ops.resolve(c->opaque,"kernel32.dll","GetSystemDirectoryA"):0;
    uint32_t n=f?((uint32_t (W32API *)(char *,uint32_t))f)(out,260):0;
    if(!n || n>=260)return 0;
    if(out[n-1]=='\\')out[n-1]=0;return 1;
}
static int exists(struct w16ui *c,const char *path) {
    uintptr_t f=c->ops.resolve?c->ops.resolve(c->opaque,"kernel32.dll","GetFileAttributesA"):0;
    return f && ((uint32_t (W32API *)(const char *))f)(path)!=0xffffffffu;
}
/* Index+1 of the system module named by path (a bare name or a name in the
 * system directory) when no such file exists in the system directory. */
static int system_module(struct w16ui *c,const char *path,const char *directory) {
    const char *base=path;for(const char *p=path;*p;p++)if(*p=='\\' || *p=='/' || *p==':')base=p+1;
    char system[260];if(!system_directory(c,system))return 0;
    unsigned n=length(system);
    if(directory) {
        unsigned d=length(directory);while(d && directory[d-1]=='\\')d--;
        if(d!=n || !same(directory,system,n))return 0;
    } else if(base!=path) {
        unsigned d=(unsigned)(base-path);if(d && path[d-1]=='\\')d--;
        if(d!=n || !same(path,system,n))return 0;
    }
    for(unsigned i=0;i<sizeof(system16)/sizeof(system16[0]);i++)if(same(base,system16[i].file,13)) {
        char file[300];unsigned at=0;for(unsigned j=0;j<n;j++)file[at++]=system[j];file[at++]='\\';
        for(unsigned j=0;base[j] && at+1<sizeof(file);j++)file[at++]=base[j];file[at]=0;
        return exists(c,file)?0:(int)i+1;
    }
    return 0;
}
/* The 16-bit (ANSI) VS_VERSION_INFO of a system module: header, key and
 * VS_FIXEDFILEINFO (FILEOS VOS_DOS_WINDOWS16), 72 bytes. */
static void system_version(unsigned index,uint8_t out[72]) {
    for(unsigned i=0;i<72;i++)out[i]=0;
    out[0]=72;out[2]=52;
    const char *key="VS_VERSION_INFO";for(unsigned i=0;key[i];i++)out[4+i]=(uint8_t)key[i];
    const uint32_t fixed[13]={0xfeef04bdu,0x10000u,W16_SYSTEM_VERSION_MS,W16_SYSTEM_VERSION_LS,W16_SYSTEM_VERSION_MS,
        W16_SYSTEM_VERSION_LS,0x3fu,0,0x00010001u,system16[index].type,system16[index].subtype,0,0};
    for(unsigned i=0;i<13;i++)for(unsigned b=0;b<4;b++)out[20+i*4+b]=(uint8_t)(fixed[i]>>(8*b));
}
/* Read an NE version resource, or use VERSION's bounded PE resource
 * lookup. A signature in arbitrary file contents is never metadata. */
static int file_version(struct w16ui *c,const char *path,uint32_t *ms,uint32_t *ls,uint32_t *type,uint32_t *subtype) {
    uintptr_t create=c->ops.resolve(c->opaque,"kernel32.dll","CreateFileA"),read=c->ops.resolve(c->opaque,"kernel32.dll","ReadFile"),
        size=c->ops.resolve(c->opaque,"kernel32.dll","GetFileSize"),close=c->ops.resolve(c->opaque,"kernel32.dll","CloseHandle");
    if(!create || !read || !size || !close || !c->ops.allocate)return 0;
    typedef HANDLE (W32API *create_fn)(const char *,uint32_t,uint32_t,void *,uint32_t,uint32_t,HANDLE);
    HANDLE h=((create_fn)create)(path,0x80000000u,1,0,3,128,0);if(!h || h==(HANDLE)(intptr_t)-1)return 0;
    uint32_t bytes=((uint32_t (W32API *)(HANDLE,uint32_t *))size)(h,0),got=0;int ok=0;
    uint8_t *data=bytes && bytes<=W16UI_TRANSFER_LIMIT?c->ops.allocate(c->opaque,bytes):0;
    if(data && ((int (W32API *)(HANDLE,void *,uint32_t,uint32_t *,void *))read)(h,data,bytes,&got,0) && got==bytes) {
        const uint8_t *resource;uint32_t resource_bytes,offset;uint16_t value_bytes;
        if(w16ui_ne_resource(data,bytes,16,1,&resource,&resource_bytes) &&
           w16ui_version_query(resource,resource_bytes,"\\",&offset,&value_bytes) && value_bytes>=52 && offset<=resource_bytes-52) {
            *ms=u32(resource+offset+8);*ls=u32(resource+offset+12);*type=u32(resource+offset+36);*subtype=u32(resource+offset+40);
            ok=u32(resource+offset)==0xfeef04bdu;
        }
    }
    if(data)c->ops.release(c->opaque,data);
    ((int (W32API *)(HANDLE))close)(h);
    if(!ok) {
        uintptr_t size_fn=c->ops.resolve(c->opaque,"version.dll","GetFileVersionInfoSizeA"),
            get=c->ops.resolve(c->opaque,"version.dll","GetFileVersionInfoA"),query=c->ops.resolve(c->opaque,"version.dll","VerQueryValueA");
        uint32_t ignored=0,capacity=size_fn?((uint32_t(W32API *)(const char *,uint32_t *))size_fn)(path,&ignored):0;
        uint8_t *buffer=get && query && capacity && capacity<=W16UI_TRANSFER_LIMIT?c->ops.allocate(c->opaque,capacity):0;
        if(buffer) {
            void *fixed=0;uint32_t fixed_bytes=0;
            if(((int(W32API *)(const char *,uint32_t,uint32_t,void *))get)(path,0,capacity,buffer) &&
               ((int(W32API *)(const void *,const char *,void **,uint32_t *))query)(buffer,"\\",&fixed,&fixed_bytes) &&
               fixed_bytes>=52 && (uintptr_t)fixed>=(uintptr_t)buffer && (uintptr_t)fixed-(uintptr_t)buffer<=capacity &&
               52<=capacity-((uintptr_t)fixed-(uintptr_t)buffer) && u32(fixed)==0xfeef04bdu) {
                const uint8_t *p=fixed;*ms=u32(p+8);*ls=u32(p+12);*type=u32(p+36);*subtype=u32(p+40);ok=1;
            }
            c->ops.release(c->opaque,buffer);
        }
    }
    return ok;
}
static uint32_t install_error(struct w16ui *c) {
    uintptr_t f=c->ops.resolve(c->opaque,"kernel32.dll","GetLastError");
    uint32_t error=f?((uint32_t(W32API *)(void))f)():0;
    return error==5?0x200u:error==32?0x400u:0;
}
/* VerInstallFile of a system module into SYSTEM while no file exists:
 * Wine 10.0 dlls/version/version.c VerInstallFileA order (temporary copy
 * expanded through LZ, versions compared, VIF_TEMPFILE or rename). */
static int install_system(struct w16ui *c,unsigned flags,const char *src,const char *dst,const char *srcdir,const char *destdir,
                          const char *curdir,unsigned module,char *temporary,uint32_t *count,uint32_t capacity,uintptr_t *out) {
    uintptr_t name=c->ops.resolve(c->opaque,"kernel32.dll","GetTempFileNameA"),move=c->ops.resolve(c->opaque,"kernel32.dll","MoveFileA"),
        remove=c->ops.resolve(c->opaque,"kernel32.dll","DeleteFileA"),install=c->ops.resolve(c->opaque,"version.dll","VerInstallFileA");
    if(!name || !move || !remove || !install)return w16ui_fail(c,127,"win16-version-native-export-missing");
    char path[260],target[300];
    if(!((uint32_t (W32API *)(const char *,const char *,uint32_t,char *))name)(destdir,"ver",0,path)){*out=0x800;return 1;}
    const char *base=path;for(const char *p=path;*p;p++)if(*p=='\\')base=p+1;
    char ignored[260];uint32_t ignored_count=sizeof(ignored);
    typedef uint32_t (W32API *install_fn)(unsigned,const char *,const char *,const char *,const char *,const char *,char *,uint32_t *);
    uint32_t copied=((install_fn)install)(1,src,base,srcdir,destdir,0,ignored,&ignored_count);
    if(copied){((int (W32API *)(const char *))remove)(path);*out=copied;return 1;}
    uint32_t ms=0,ls=0,type=0,subtype=0,result=0;
    if(!file_version(c,path,&ms,&ls,&type,&subtype))result=2|4;
    else {
        if(ms<W16_SYSTEM_VERSION_MS || (ms==W16_SYSTEM_VERSION_MS && ls<W16_SYSTEM_VERSION_LS))result|=2|4;
        if(type!=system16[module-1].type || subtype!=system16[module-1].subtype)result|=2|0x20;
    }
    if(result) {
        unsigned n=length(base);
        if(n+1>capacity){((int (W32API *)(const char *))remove)(path);result|=0x40000;*count=n+1;}
        else {for(unsigned i=0;i<=n;i++)temporary[i]=base[i];*count=n+1;result|=1;}
        *out=result;return 1;
    }
    unsigned at=0,d=length(destdir);for(unsigned i=0;i<d;i++)target[at++]=destdir[i];
    if(at && target[at-1]!='\\')target[at++]='\\';
    for(unsigned i=0;dst[i] && at+1<sizeof(target);i++)target[at++]=dst[i];target[at]=0;
    if(!(flags&2) && curdir && curdir[0]) {
        unsigned n=length(curdir),dest=length(destdir);while(n && curdir[n-1]=='\\')n--;while(dest && destdir[dest-1]=='\\')dest--;
        if(n!=dest || !same(curdir,destdir,n)) {
            char current[300];unsigned file=length(dst);
            if(n+1+file>=sizeof(current)){((int(W32API *)(const char *))remove)(path);*out=0x200;return 1;}
            for(unsigned i=0;i<n;i++)current[i]=curdir[i];current[n++]='\\';
            for(unsigned i=0;i<=file;i++)current[n+i]=dst[i];
            if(exists(c,current) && !((int(W32API *)(const char *))remove)(current))result|=0x4000|install_error(c);
        }
    }
    if(!((int (W32API *)(const char *,const char *))move)(path,target)) {
        result|=0x2000|install_error(c);((int (W32API *)(const char *))remove)(path);
    }
    *out=result;return 1;
}
int w16ui_version_export(struct w16ui *c,const struct w16ui_export *e,const uint32_t *a,
                         struct w16ui_scope *s,uintptr_t *out) {
    *out=0;
    if(e->ordinal==2 || e->ordinal==3) {
        const char *path=w16ui_scope_string(c,s,a[0],0);
        if(!path)return 0;
        if(!c->ops.file_image)return w16ui_fail(c,50,"win16-version-file-image-unbound");
        const uint8_t *image,*data;uint32_t size,bytes,offset=0;
        if(!c->ops.file_image(c->opaque,path,&image,&size))return 1;
        if(e->ordinal==3 && a[3]) {
            offset=a[3];if(offset>size)return 1;bytes=size-offset;data=image+offset;
        } else {
            const char *type_name=a[1]>>16?w16ui_scope_string(c,s,a[1],0):0;
            const char *id_name=a[2]>>16?w16ui_scope_string(c,s,a[2],0):0;
            if(((a[1]>>16) && !type_name) || ((a[2]>>16) && !id_name))return 0;
            if(!ne_resource(image,size,type_name?0:a[1],type_name,id_name?0:a[2],id_name,&data,&bytes))return 1;
            offset=(uint32_t)(data-image);
        }
        if(e->ordinal==2){*out=bytes;return !a[3] || w16ui_write(c,a[3],&offset,4);}
        if(bytes>a[4])bytes=a[4];*out=bytes;return w16ui_write_huge(c,a[5],data,bytes);
    }
    if(e->ordinal==8 || e->ordinal==9) {
        unsigned strings=e->ordinal==8?3:5;
        const char *text[5]={0};
        for(unsigned i=0;i<strings;i++) {
            text[i]=w16ui_scope_string(c,s,a[i+1],0);
            if(a[i+1] && !text[i])return 0;
        }
        unsigned index=e->ordinal==8?4:6;
        uint16_t capacity;uint32_t count;
        if(!w16ui_read(c,a[index+1],&capacity,2))return 0;
        count=capacity;char *first=w16ui_scope_block(c,s,count);
        if(!first)return 0;
        if(e->ordinal==9 && capacity && !w16ui_read(c,a[index],first,capacity))return 0;
        uintptr_t address=c->ops.resolve(c->opaque,"version.dll",e->ordinal==8?"VerFindFileA":"VerInstallFileA");
        if(!address)return w16ui_fail(c,127,"win16-version-native-export-missing");
        if(e->ordinal==8) {
            uint16_t second_capacity;if(!w16ui_read(c,a[7],&second_capacity,2))return 0;
            uint32_t second_count=second_capacity;char *second=w16ui_scope_block(c,s,second_count);if(!second)return 0;
            typedef uint32_t (W32API *fn)(unsigned,const char *,const char *,const char *,char *,uint32_t *,char *,uint32_t *);
            *out=((fn)address)(a[0],text[0],text[1],text[2],first,&count,second,&second_count);
            char system[260];
            if(text[0] && (!capacity || !first[0] || count<=1) && system_module(c,text[0],0) && system_directory(c,system)) {
                unsigned n=length(system);
                if(n+1>capacity)*out|=8;   /* VFF_BUFFTOOSMALL */
                else {
                    unsigned d=0;while(d<second_capacity && second[d])d++;
                    while(d && second[d-1]=='\\')d--;
                    for(unsigned i=0;i<=n;i++)first[i]=system[i];
                    *out=(*out&~1u)|(d && (d!=n || !same(second,system,n))?1u:0u);
                }
                count=n+1;
            }
            uint16_t returned=(uint16_t)(second_count>65535?65535:second_count);
            if(!w16ui_write(c,a[7],&returned,2) || (second_capacity && !w16ui_write(c,a[6],second,second_count<second_capacity?second_count:second_capacity)))return 0;
        } else {
            /* text: source, destination, source dir, destination dir, current dir. */
            const char *destdir=text[3] && text[3][0]?text[3]:text[2];
            unsigned module=!(a[0]&1) && text[1] && destdir?(unsigned)system_module(c,text[1],destdir):0;
            if(module && text[0]) {
                if(!install_system(c,a[0],text[0],text[1],text[2],destdir,text[4],module,first,&count,capacity,out))return 0;
            } else {
                typedef uint32_t (W32API *fn)(unsigned,const char *,const char *,const char *,const char *,const char *,char *,uint32_t *);
                *out=((fn)address)(a[0],text[0],text[1],text[2],text[3],text[4],first,&count);
            }
        }
        uint16_t returned=(uint16_t)(count>65535?65535:count);
        return w16ui_write(c,a[index+1],&returned,2) && (!capacity || w16ui_write(c,a[index],first,count<capacity?count:capacity));
    }
    if(e->ordinal==10) {
        char *buffer=w16ui_scope_block(c,s,a[2]);if(!buffer)return 0;
        uintptr_t address=c->ops.resolve(c->opaque,"kernel32.dll","VerLanguageNameA");
        if(!address)return w16ui_fail(c,127,"win16-version-native-export-missing");
        typedef uint32_t (W32API *fn)(uint32_t,char *,uint32_t);
        *out=((fn)address)(a[0],buffer,a[2]);
        return !a[2] || w16ui_write(c,a[1],buffer,a[2]);
    }
    if(e->ordinal==11) {
        uint16_t bytes;
        if(!w16ui_read(c,a[0],&bytes,2))return 0;
        uint8_t *data=w16ui_scope_block(c,s,bytes);
        const char *path=w16ui_scope_string(c,s,a[1],0);
        if(!data || !path || !w16ui_read(c,a[0],data,bytes))return 0;
        uint32_t offset;uint16_t length;
        if(!w16ui_version_query(data,bytes,path,&offset,&length))return 1;
        if(offset>65535u-(a[0]&65535))return w16ui_fail(c,487,"win16-version-pointer-overflow");
        uint32_t p=a[0]+offset;
        if(!w16ui_write(c,a[2],&p,4) || (a[3] && !w16ui_write(c,a[3],&length,2)))return 0;
        *out=1;return 1;
    }
    if(e->ordinal==6 || e->ordinal==7) {
        const char *path=w16ui_scope_string(c,s,a[0],0);const uint8_t *data;uint32_t bytes;
        if(!path)return 0;
        int module=system_module(c,path,0);
        if(module) {
            uint8_t block[72];system_version((unsigned)module-1,block);
            if(e->ordinal==6){uint32_t zero=0;if(a[1] && !w16ui_write(c,a[1],&zero,4))return 0;*out=72;return 1;}
            uint32_t n=a[2]<72?a[2]:72;if(n && !w16ui_write_huge(c,a[3],block,n))return 0;*out=n;return 1;
        }
        int found=c->ops.file_resource && c->ops.file_resource(c->opaque,path,16,1,&data,&bytes);
        if(!found && e->ordinal==6) {
            /* Preserve the round-1 PE size query. Native version.dll owns
             * PE lookup; it cannot interpret an ANSI NE resource tree. */
            uintptr_t address=c->ops.resolve?c->ops.resolve(c->opaque,"version.dll","GetFileVersionInfoSizeA"):0;
            if(address) {
                uint32_t ignored=0;
                typedef uint32_t (W32API *fn)(const char *,uint32_t *);
                *out=((fn)address)(path,&ignored);
                return !a[1] || w16ui_write(c,a[1],&ignored,4);
            }
        }
        if(!found && e->ordinal==7) {
            uintptr_t size_address=c->ops.resolve(c->opaque,"version.dll","GetFileVersionInfoSizeA");
            uintptr_t get_address=c->ops.resolve(c->opaque,"version.dll","GetFileVersionInfoA");
            if(!size_address || !get_address)return w16ui_fail(c,127,"win16-version-native-export-missing");
            typedef uint32_t (W32API *size_fn)(const char *,uint32_t *);
            typedef int (W32API *get_fn)(const char *,uint32_t,uint32_t,void *);
            uint32_t ignored=0,count=((size_fn)size_address)(path,&ignored);
            if(!count)return 1;
            if(count>131080 || !c->ops.allocate || !c->ops.release)return w16ui_fail(c,8,"win16-version-block-size");
            uint8_t *raw=c->ops.allocate(c->opaque,count),*converted=c->ops.allocate(c->opaque,count);
            if(!raw || !converted){if(raw)c->ops.release(c->opaque,raw);if(converted)c->ops.release(c->opaque,converted);return w16ui_fail(c,8,"win16-version-allocation");}
            int ok=((get_fn)get_address)(path,0,count,raw);
            uint32_t converted_bytes=0;
            if(ok)ok=w16ui_version_ansi(raw,count,converted,count,&converted_bytes);
            if(ok){*out=converted_bytes<a[2]?converted_bytes:a[2];ok=w16ui_write_huge(c,a[3],converted,(uint32_t)*out);}
            c->ops.release(c->opaque,raw);c->ops.release(c->opaque,converted);return ok;
        }
        if(!found)return c->ops.file_resource?1:w16ui_fail(c,50,"win16-version-file-resources-unbound");
        if(e->ordinal==6) {
            uint32_t zero=0;
            if(a[1] && !w16ui_write(c,a[1],&zero,4))return 0;
            *out=bytes;return 1;
        }
        if(bytes>a[2])bytes=a[2];
        if(bytes && !w16ui_write_huge(c,a[3],data,bytes))return 0;
        *out=bytes;return 1;
    }
    return w16ui_fail(c,50,"win16-version-export");
}
