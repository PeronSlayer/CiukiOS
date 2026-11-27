/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright 2026 CiukiOS contributors. Bounded PE32 version resources. */
#include "../services/files.h"
extern uint8_t w32r_scalar_ansi(uint32_t);
extern uint32_t w32r_ansi_scalar(uint8_t);
#ifdef W32_HOST_MODEL
extern int w32_builtin_version(const char *,uint16_t *) __attribute__((weak));
#else
extern int w32_builtin_version(const char *,uint16_t *);
#endif
/* fx-inst-sysfacts: the builtin's version answers for the file the loader
 * really binds, i.e. a bare name or a name in a system directory (where no
 * physical copy need exist). Any other path is the file itself: a setup's
 * bundled D:\\REDIST\\COMCTL32.DLL or a game folder's own MSVCRT.DLL
 * reports its own resource, as on Windows, so the installer's comparison of
 * its copy with the system's sees two versions. */
static int system_directory(const char *path)
{
    static const char *const directories[]={"C:\\WINDOWS\\SYSTEM","C:\\WINDOWS\\SYSTEM32",
        "C:\\System\\Win32","C:\\CiukiOS\\System\\Win32"};
    unsigned end=0;for(unsigned i=0;path[i];i++)if(path[i]=='\\'||path[i]=='/')end=i+1;
    if(!end)return 1;                                   /* bare name */
    unsigned length=end-1;                              /* directory without its separator */
    for(unsigned d=0;d<sizeof(directories)/sizeof(*directories);d++){
        const char *x=directories[d];unsigned k=0;
        for(;k<length&&x[k];k++){
            unsigned a=(uint8_t)path[k],b=(uint8_t)x[k];
            if(a=='/')a='\\';if(a>='a'&&a<='z')a-=32;if(b>='a'&&b<='z')b-=32;
            if(a!=b)break;
        }
        if(k==length&&!x[k])return 1;
    }
    return 0;
}
static int builtin(const void *name,int wide,uint8_t out[92]) {
    char path[1040];
    if(!name)return 0;
    if(wide){unsigned i=0;const WCHAR *w=name;for(;w[i] && i+1<sizeof(path);i++){if(w[i]>127)return 0;path[i]=(char)w[i];}if(w[i])return 0;path[i]=0;name=path;}
    if(!system_directory(name))return 0;
    uint16_t v[4];
#ifdef W32_HOST_MODEL
    if(!w32_builtin_version)return 0;
#endif
    if(!w32_builtin_version(name,v))return 0;
    w32_fill(out,0,92);w32_put16(out,92);w32_put16(out+2,52);
    const char *key="VS_VERSION_INFO";for(unsigned i=0;i<16;i++)w32_put16(out+6+i*2,(uint16_t)key[i]);
    w32_put32(out+40,0xfeef04bdu);w32_put32(out+44,0x10000);
    uint32_t ms=(uint32_t)v[0]<<16|v[1],ls=(uint32_t)v[2]<<16|v[3];
    w32_put32(out+48,ms);w32_put32(out+52,ls);w32_put32(out+56,ms);w32_put32(out+60,ls);
    w32_put32(out+64,0x3f);w32_put32(out+72,0x40004);w32_put32(out+76,2);return 1;
}
static uint32_t align4(uint32_t n){return (n+3)&~3u;}
/* f5-20A: Unicode file names go through ACP 1252 to the ANSI CreateFileA
 * path of KERNEL32 (whose CreateFileW is a Windows 9x refusal); a name
 * outside the code page fails with ERROR_INVALID_NAME. */
static int open_name(const void *name,int wide,struct w32v_file *f)
{
    if(!wide)return w32v_open(name,0,f);
    char a[1040];uint32_t i=0;
    for(const WCHAR *w=name;w[i];i++){
        uint8_t c=w32r_scalar_ansi(w[i]);
        if(i+1>=sizeof(a)){w32r_last_error(206);return 0;}
        if(c=='?'&&w[i]!='?'){w32r_last_error(123);return 0;}
        a[i]=(char)c;
    }
    a[i]=0;return w32v_open(a,0,f);
}
struct resources {struct w32v_file *file;uint32_t pe,sections,count,rva,bytes,offset;};
static int rva_file(struct resources *r,uint32_t rva,uint32_t n,uint32_t *out)
{
    for(uint32_t i=0;i<r->count;i++){
        uint8_t section[40];if(!w32v_read(r->file,r->sections+i*40,section,40))return 0;
        uint32_t va=w32_u32(section+12),raw=w32_u32(section+16),off=w32_u32(section+20);
        if(rva>=va&&rva-va<=raw&&n<=raw-(rva-va)&&off<=r->file->size&&rva-va<=r->file->size-off&&n<=r->file->size-off-(rva-va)){
            *out=off+rva-va;return 1;}
    }
    return 0;
}
static int resource_read(struct resources *r,uint32_t offset,void *out,uint32_t n)
{return offset<=r->bytes&&n<=r->bytes-offset&&w32v_read(r->file,r->offset+offset,out,n);}
static int child(struct resources *r,uint32_t directory,uint32_t id,int any,int is_dir,uint32_t *out)
{
    uint8_t h[16];if(!resource_read(r,directory,h,16))return 0;uint32_t count=w32_u16(h+12)+(uint32_t)w32_u16(h+14);
    if(count>4096||directory>r->bytes-16||count>(r->bytes-directory-16)/8)return 0;
    uint32_t fallback=UINT32_MAX;
    for(uint32_t i=0;i<count;i++){
        uint8_t item[8];if(!resource_read(r,directory+16+i*8,item,8))return 0;
        uint32_t name=w32_u32(item),value=w32_u32(item+4);
        if((value>>31)!=(unsigned)is_dir)return 0;
        if(any&&fallback==UINT32_MAX)fallback=value&0x7fffffff;
        if(name==id){*out=value&0x7fffffff;return 1;}
    }
    if(any&&fallback!=UINT32_MAX){*out=fallback;return 1;}return 0;
}
/* fx-installers: 16-bit NE images keep RT_VERSION (0x8010) in the NE
 * resource table (Microsoft "Executable-File Header Format" / Windows 3.1
 * SDK: rscAlignShift, TYPEINFO {rtTypeID, rtResourceCount, reserved},
 * NAMEINFO {rnOffset, rnLength, rnFlags, rnID, reserved}, offsets and
 * lengths in alignment units). Microsoft Learn VerQueryValue: "works on
 * 16-, 32-, and 64-bit file images"; Windows 98 reads them for the 16-bit
 * setup DLLs and drivers VerInstallFile compares. */
static int locate_ne(struct w32v_file *file,uint32_t ne,uint32_t *off,uint32_t *size)
{
    uint8_t h[64];if(ne>file->size||!w32v_read(file,ne,h,64))return 0;
    uint32_t table=ne+w32_u16(h+0x24),end=ne+w32_u16(h+0x26);
    if(table==ne||table+2>file->size)return 0;
    uint8_t w[2];if(!w32v_read(file,table,w,2))return 0;uint32_t shift=w32_u16(w),at=table+2;if(shift>16)return 0;
    for(unsigned types=0;types<256;types++){
        uint8_t t[8];if(at+2>file->size||!w32v_read(file,at,t,2))return 0;
        uint32_t id=w32_u16(t);if(!id)return 0;
        if(at+8>file->size||!w32v_read(file,at,t,8))return 0;
        uint32_t count=w32_u16(t+2);at+=8;if(count>4096)return 0;
        if(end>table&&at+count*12>end&&w32_u16(h+0x26))return 0;
        if(id==0x8010&&count){
            uint8_t e[12];if(!w32v_read(file,at,e,12))return 0;
            uint64_t o=(uint64_t)w32_u16(e)<<shift,n=(uint64_t)w32_u16(e+2)<<shift;
            if(n<4||o>file->size||n>file->size-o)return 0;
            uint8_t first[2];if(!w32v_read(file,(uint32_t)o,first,2))return 0;
            uint32_t length=w32_u16(first);if(length<4||length>n)return 0;
            *off=(uint32_t)o;*size=length;return 2;
        }
        at+=count*12;
    }
    return 0;
}
static int locate(struct w32v_file *file,uint32_t *off,uint32_t *size)
{
    uint8_t dos[64],nt[248];struct resources r={.file=file};
    if(!w32v_read(file,0,dos,64)||dos[0]!='M'||dos[1]!='Z')return 0;
    r.pe=w32_u32(dos+60);
    uint8_t sig[2];if(r.pe<=file->size-2&&w32v_read(file,r.pe,sig,2)&&sig[0]=='N'&&sig[1]=='E')return locate_ne(file,r.pe,off,size);
    if(!w32v_read(file,r.pe,nt,sizeof(nt))||w32_u32(nt)!=0x4550||w32_u16(nt+4)!=0x14c||w32_u16(nt+24)!=0x10b)return 0;
    r.count=w32_u16(nt+6);uint32_t optional=w32_u16(nt+20);
    if(!r.count||r.count>96||optional<224||r.pe>UINT32_MAX-24-optional||w32_u32(nt+116)<3)return 0;
    r.sections=r.pe+24+optional;r.rva=w32_u32(nt+136);r.bytes=w32_u32(nt+140);
    if(r.bytes<16||!rva_file(&r,r.rva,r.bytes,&r.offset))return 0;
    uint32_t type,name,leaf;uint8_t entry[16];
    if(!child(&r,0,16,0,1,&type)||!child(&r,type,1,1,1,&name)||!child(&r,name,1033,1,0,&leaf)||!resource_read(&r,leaf,entry,16))return 0;
    *size=w32_u32(entry+4);return *size>=6&&*size<=65535&&rva_file(&r,w32_u32(entry),*size,off);
}
/* ANSI conversions live in the caller's GetFileVersionInfo block, preserving
 * simultaneous query pointers. Track only buffers produced by this DLL;
 * arbitrary W queries need no tracking and never write past wLength. */
struct buffer {const void *address;uint32_t capacity;};
static struct buffer buffers[64];static uint32_t next_buffer;
static volatile uint32_t buffer_lock;
static void lock_buffers(void){while(__atomic_exchange_n(&buffer_lock,1,__ATOMIC_ACQUIRE)){} }
static void unlock_buffers(void){__atomic_store_n(&buffer_lock,0,__ATOMIC_RELEASE);}
static uint32_t version_size(const void *name,int wide,uint32_t *handle)
{
    if(handle)*handle=0;if(!name){w32r_last_error(87);return 0;}
    uint8_t b[92];if(builtin(name,wide,b))return 192;
    struct w32v_file f;if(!open_name(name,wide,&f))return 0;
    uint32_t off,n;int ok=locate(&f,&off,&n);w32v_close(&f);
    if(!ok){w32r_last_error(1813);return 0;}
    return ok==2?align4(n)+2*n+8:align4(n)+n+8;  /* room for the A/W conversions */
}
uint32_t W32API GetFileVersionInfoSizeA(const char *n,uint32_t *h){return version_size(n,0,h);}
uint32_t W32API GetFileVersionInfoSizeW(const WCHAR *n,uint32_t *h){return version_size(n,1,h);}
static int version_get(const void *name,int wide,uint32_t ignored,uint32_t cap,void *out)
{
    (void)ignored;if(!name||!out){w32r_last_error(87);return 0;}
    uint8_t b[92];if(builtin(name,wide,b)){
        w32_copy(out,b,cap<sizeof(b)?cap:sizeof(b));return 1;
    }
    struct w32v_file f;if(!open_name(name,wide,&f))return 0;uint32_t off,n;int ok=locate(&f,&off,&n);
    if(!ok){w32v_close(&f);w32r_last_error(1813);return 0;}
    /* Microsoft Learn GetFileVersionInfo: a short buffer receives the
     * truncated information (fx-installers; Wine copies min(len, size)). */
    ok=w32v_read(&f,off,out,cap<n?cap:n);w32v_close(&f);if(!ok){w32r_last_error(13);return 0;}
    lock_buffers();unsigned slot=64;for(unsigned i=0;i<64;i++)if(buffers[i].address==out){slot=i;break;}
    if(slot==64)slot=next_buffer++%64;buffers[slot]=(struct buffer){out,cap};unlock_buffers();return 1;
}
int W32API GetFileVersionInfoA(const char *n,uint32_t h,uint32_t c,void *o){return version_get(n,0,h,c,o);}
int W32API GetFileVersionInfoW(const WCHAR *n,uint32_t h,uint32_t c,void *o){return version_get(n,1,h,c,o);}
struct block {uint32_t start,end,value,length,children,type;};
static int block(const uint8_t *b,uint32_t start,uint32_t limit,struct block *out)
{
    if(start>limit||limit-start<6)return 0;uint32_t n=w32_u16(b+start),length=w32_u16(b+start+2),type=w32_u16(b+start+4);
    if(n<8||n>limit-start||type>1)return 0;uint32_t p=start+6,end=start+n;
    while(p+2<=end&&w32_u16(b+p))p+=2;if(p+2>end)return 0;p=align4(p+2);
    uint32_t bytes=type?length*2:length;if(p>end||bytes>end-p)return 0;
    *out=(struct block){start,end,p,length,align4(p+bytes),type};return 1;
}
static uint16_t lower(uint16_t c){return c>='A'&&c<='Z'?(uint16_t)(c+32):c;}
static int match(const uint8_t *b,uint32_t start,uint32_t end,const WCHAR *name,uint32_t len)
{
    if(start>end||len>(end-start)/2||len*2+2>end-start)return 0;
    for(uint32_t i=0;i<len;i++)if(lower(w32_u16(b+start+i*2))!=lower(name[i]))return 0;return !w32_u16(b+start+len*2);
}
/* fx-installers: conversions of blocks this DLL did not fill (a copy, a
 * LockResource view, a truncated buffer) go to a process arena instead of
 * failing: Windows 98 converts in place, so a copied block still answers
 * its strings. Equal conversions of the same source are shared, so a
 * repeated query never grows the arena. */
static uint8_t arena[32768];static uint32_t arena_used;
struct converted {const void *source;uint32_t at,bytes;};
static struct converted conversions[256];static uint32_t conversion_count;
static void *convert(const uint8_t *src,uint32_t length,int to_ansi,uint32_t *out_bytes)
{
    uint32_t bytes=to_ansi?length:length*2;*out_bytes=bytes;
    lock_buffers();
    for(uint32_t k=0;k<conversion_count;k++){
        struct converted *c=&conversions[k];if(c->source!=src||c->bytes!=bytes)continue;
        int same=1;const uint8_t *d=arena+c->at;
        for(uint32_t i=0;i<length&&same;i++){
            if(to_ansi)same=d[i]==w32r_scalar_ansi(w32_u16(src+i*2));
            else same=w32_u16(d+i*2)==(uint16_t)w32r_ansi_scalar(src[i]);
        }
        if(same){unlock_buffers();return arena+c->at;}
    }
    uint32_t at=align4(arena_used);
    if(conversion_count==256||at>sizeof(arena)||bytes>sizeof(arena)-at){unlock_buffers();return 0;}
    uint8_t *d=arena+at;
    for(uint32_t i=0;i<length;i++){
        if(to_ansi)d[i]=w32r_scalar_ansi(w32_u16(src+i*2));
        else w32_put16(d+i*2,(uint16_t)w32r_ansi_scalar(src[i]));
    }
    conversions[conversion_count++]=(struct converted){src,at,bytes};arena_used=at+bytes;
    unlock_buffers();return d;
}
/* Windows 3.1 VS_VERSION_INFO: WORD wLength, WORD wValueLength, ANSI key,
 * value at the next DWORD boundary, children after it; no wType. Wine
 * VersionInfoIs16: a printable key byte at offset 4. */
static int is16(const uint8_t *b){return b[4]>=' ';}
struct block16 {uint32_t start,end,key,value,length,children;};
static int block16(const uint8_t *b,uint32_t start,uint32_t limit,struct block16 *out)
{
    if(start>limit||limit-start<5)return 0;uint32_t n=w32_u16(b+start),length=w32_u16(b+start+2);
    if(n<5||n>limit-start)return 0;uint32_t p=start+4,end=start+n;
    while(p<end&&b[p])p++;if(p>=end)return 0;
    uint32_t value=align4(p+1);if(value>end)value=end;
    if(length>end-value)return 0;
    *out=(struct block16){start,end,start+4,value,length,align4(value+length)};return 1;
}
static int query16(const uint8_t *b,uint32_t n,const WCHAR *path,void **out,uint32_t *length,int ansi)
{
    struct block16 current;if(!block16(b,0,n,&current)){w32r_last_error(13);return 0;}
    const WCHAR *whole=path;
    while(*path){if(*path=='\\'){path++;continue;}const WCHAR *p=path;while(*path&&*path!='\\')path++;uint32_t len=(uint32_t)(path-p),at=current.children;int found=0;
        while(at<current.end){struct block16 c;if(!block16(b,at,current.end,&c)){w32r_last_error(13);return 0;}
            uint32_t i=0;for(;i<len&&c.key+i<c.end;i++)if(lower(b[c.key+i])!=lower(p[i]))break;
            if(i==len&&c.key+i<c.end&&!b[c.key+i]){current=c;found=1;break;}at=align4(c.end);}
        if(!found){w32r_last_error(1813);return 0;}}
    void *value=(void *)(b+current.value);uint32_t bytes=current.length;
    /* VerQueryValueW widens the text values (not the root, not VarFileInfo). */
    while(*whole=='\\')whole++;
    int text=*whole&&!(lower(whole[0])=='v'&&lower(whole[1])=='a'&&lower(whole[2])=='r');
    if(!ansi&&text&&bytes){uint32_t wide;value=convert(b+current.value,bytes,0,&wide);if(!value){w32r_last_error(122);return 0;}}
    *out=value;*length=bytes;return 1;
}
static int query(const void *data,const WCHAR *path,void **out,uint32_t *length,int ansi)
{
    if(!data||!path||!out||!length){w32r_last_error(87);return 0;}
    const uint8_t *b=data;uint32_t n=w32_u16(b),cap=0;struct block current;
    lock_buffers();for(unsigned i=0;i<64;i++)if(buffers[i].address==data){cap=buffers[i].capacity;break;}unlock_buffers();
    uint32_t limit=cap&&cap<n?cap:n;  /* a truncated GetFileVersionInfo buffer */
    if(limit>=5&&is16(b))return query16(b,limit,path,out,length,ansi);
    if(!block(b,0,limit,&current))goto invalid;
    while(*path){if(*path=='\\'){path++;continue;}const WCHAR *p=path;while(*path&&*path!='\\')path++;uint32_t len=(uint32_t)(path-p),at=current.children;int found=0;
        while(at<current.end){struct block c;if(!block(b,at,current.end,&c))goto invalid;
            if(match(b,at+6,c.value,p,len)){current=c;found=1;break;}at=align4(c.end);}
        /* Windows sets ERROR_RESOURCE_TYPE_NOT_FOUND and leaves the
         * outputs alone (Wine test_VerQueryValueA). */
        if(!found){w32r_last_error(1813);return 0;}}
    /* An empty text value points at the key's terminating NUL (Wine
     * test_VerQueryValue_EmptyData): an empty string for A and W. */
    if(current.type&&!current.length){
        uint32_t k=current.start+6;while(k+2<=current.value&&w32_u16(b+k))k+=2;
        *out=(void *)(b+k);*length=0;return 1;
    }
    *length=current.length;*out=(void *)(b+current.value);
    if(ansi&&current.type){
        uint32_t scratch=align4(n)+current.value/2;
        if(cap&&scratch<=cap&&current.length<=cap-scratch){
            uint8_t *p=(uint8_t *)data+scratch;
            for(uint32_t i=0;i<current.length;i++)p[i]=w32r_scalar_ansi(w32_u16(b+current.value+i*2));
            *out=p;
        }else{
            uint32_t bytes;void *p=convert(b+current.value,current.length,1,&bytes);
            if(!p){w32r_last_error(122);return 0;}*out=p;
        }
    }
    return 1;
invalid:w32r_last_error(13);return 0;
}
int W32API VerQueryValueW(const void *d,const WCHAR *p,void **o,uint32_t *n){return query(d,p,o,n,0);}
int W32API VerQueryValueA(const void *d,const char *p,void **o,uint32_t *n)
{
    if(!p){w32r_last_error(87);return 0;}WCHAR path[1024];uint32_t i=0;
    for(;p[i];i++){if(i>=1023){w32r_last_error(87);return 0;}path[i]=(uint8_t)p[i];}path[i]=0;return query(d,path,o,n,1);
}
static uint32_t find_file(uint32_t flags,const void *file,const void *windows,const void *app,void *current,uint32_t *cl,void *dest,uint32_t *dl,int wide)
{
    if(!file||!app||!cl||!dl||flags&~1u){w32r_last_error(87);return 4;}
    /* fx-installers: the name is converted straight into `full` (no copy
     * of its own), keeping the frame under the 4 KiB limit. */
    WCHAR directories[3][260],full[520];uint32_t lengths[3]={0,0,0},name_length=0;
    const char *fallback="C:\\WINDOWS";
    for(unsigned d=0;d<2;d++){
        const void *input=d?app:windows;uint32_t n=0;
        for(;;){uint32_t c=input?(wide?((const WCHAR *)input)[n]:w32r_ansi_scalar(((const uint8_t *)input)[n])):(uint8_t)fallback[n];
            if(!c)break;if(n>=251){w32r_last_error(206);return 4;}directories[d][n++]=(WCHAR)c;}
        while(n&&(directories[d][n-1]=='\\'||directories[d][n-1]=='/'))n--;
        directories[d][n]=0;lengths[d]=n;
    }
    for(;;){uint32_t c=wide?((const WCHAR *)file)[name_length]:w32r_ansi_scalar(((const uint8_t *)file)[name_length]);
        if(!c)break;if(name_length>=259||c=='\\'||c=='/'||c==':'){w32r_last_error(87);return 4;}name_length++;}
    if(!name_length){w32r_last_error(87);return 4;}
    w32_copy(directories[2],directories[0],lengths[0]*2);const char *system="\\SYSTEM";
    for(unsigned i=0;i<7;i++)directories[2][lengths[0]+i]=(uint8_t)system[i];lengths[2]=lengths[0]+7;directories[2][lengths[2]]=0;
    int found=-1;const unsigned order[]={1,2,0};
    for(unsigned i=0;i<3;i++){
        unsigned d=order[i];uint32_t len=lengths[d];w32_copy(full,directories[d],len*2);full[len++]='\\';
        for(uint32_t k=0;k<=name_length;k++)full[len+k]=(WCHAR)(k==name_length?0:wide?((const WCHAR *)file)[k]:w32r_ansi_scalar(((const uint8_t *)file)[k]));
        struct w32v_file f;if(open_name(full,1,&f)){w32v_close(&f);found=(int)d;break;}
    }
    unsigned destination=flags&1?2:1;uint32_t nc=found<0?0:lengths[found],nd=lengths[destination],result=found>=0&&(unsigned)found!=destination?1:0;
    if(!current||*cl<=nc)result|=4;
    else if(wide){if(nc)w32_copy(current,directories[found],nc*2);((WCHAR *)current)[nc]=0;}
    else{for(uint32_t i=0;i<nc;i++)((char *)current)[i]=(char)w32r_scalar_ansi(directories[found][i]);((char *)current)[nc]=0;}
    if(!dest||*dl<=nd)result|=4;
    else if(wide)w32_copy(dest,directories[destination],(nd+1)*2);
    else{for(uint32_t i=0;i<=nd;i++)((char *)dest)[i]=(char)w32r_scalar_ansi(directories[destination][i]);}
    *cl=nc+1;*dl=nd+1;return result;
}
uint32_t W32API VerFindFileA(uint32_t f,const char *n,const char *w,const char *a,char *c,uint32_t *cl,char *d,uint32_t *dl){return find_file(f,n,w,a,c,cl,d,dl,0);}
uint32_t W32API VerFindFileW(uint32_t f,const WCHAR *n,const WCHAR *w,const WCHAR *a,WCHAR *c,uint32_t *cl,WCHAR *d,uint32_t *dl){return find_file(f,n,w,a,c,cl,d,dl,1);}
