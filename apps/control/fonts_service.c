/* SPDX-License-Identifier: MIT */
#include "fonts_service.h"
#include <w32/server.h>
#include <errno.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
static const char fonts_key[]="Software\\Microsoft\\Windows\\CurrentVersion\\Fonts";
struct reply { struct w32r_reply r; uint8_t bytes[2048]; };
static int error(uint32_t e)
{ switch(e) { case 0:return 0; case 2:case 3:return -ENOENT; case 5:return -EACCES;
    case 8:return -ENOMEM; case 80:case 183:return -EEXIST; case 259:return -ENOENT; default:return -EIO; } }
static int call(struct cp_font_services *s,unsigned op,uint32_t key,const char *name,
                const void *data,unsigned bytes,unsigned index,struct reply *out)
{
    const char *path=(op==W32R_OPEN || op==W32R_CREATE) ? fonts_key : "";
    if(!name)name="";
    size_t p=strlen(path)+1,n=strlen(name)+1,total=sizeof(struct w32r_request)+p+n+bytes;
    uint8_t *wire=calloc(1,total); if(!wire)return -ENOMEM;
    struct w32r_request r={.version=1,.op=op,.key=key,.path_bytes=(uint32_t)p,.name_bytes=(uint32_t)n,
        .access=op==W32R_OPEN ? 0x20019 : op==W32R_CREATE ? 0x2001f : 0,.index=index,
        .type=op==W32R_SET ? 1 : 0,.data_bytes=bytes};
    memcpy(wire,&r,sizeof(r)); memcpy(wire+sizeof(r),path,p); memcpy(wire+sizeof(r)+p,name,n);
    if(bytes)memcpy(wire+sizeof(r)+p+n,data,bytes);
    uint32_t used=0,e=s->registry(wire,(uint32_t)total,out,sizeof(*out),&used); free(wire);
    if(e)return error(e);
    if(used<sizeof(out->r) || out->r.version!=1 || out->r.name_bytes>1020 || out->r.data_bytes>sizeof(out->bytes))return -EIO;
    if(out->r.error)return error(out->r.error);
    unsigned names=op==W32R_ENUM_VALUE ? out->r.name_bytes+1 : 0;
    if(used!=sizeof(out->r)+names+out->r.data_bytes || names+out->r.data_bytes>sizeof(out->bytes) ||
       (names && (out->bytes[names-1] || memchr(out->bytes,0,names-1))))return -EIO;
    return 0;
}
/* REG_SZ on the wire is UTF-16LE. Native paths and family names are UTF-8. */
static int encode(const char *in,uint8_t out[1040],unsigned *bytes)
{
    unsigned at=0;
    while(*in) {
        uint32_t c=(uint8_t)*in++; unsigned n=0; uint32_t min=0;
        if(c>=0xc2 && c<0xe0)n=1,c&=31,min=128;
        else if(c>=0xe0 && c<0xf0)n=2,c&=15,min=2048;
        else if(c>=0xf0 && c<0xf5)n=3,c&=7,min=65536;
        else if(c>=128)return -EINVAL;
        while(n--) { unsigned b=(uint8_t)*in++; if((b&0xc0)!=0x80)return -EINVAL; c=c*64+(b&63); }
        if(c<min || c>0x10ffff || (c>=0xd800 && c<=0xdfff) || at+6>1040)return -EINVAL;
        if(c>65535) { uint32_t h=0xd800+((c-65536)>>10); out[at++]=(uint8_t)h;out[at++]=(uint8_t)(h>>8);c=0xdc00+((c-65536)&1023); }
        out[at++]=(uint8_t)c;out[at++]=(uint8_t)(c>>8);
    }
    out[at++]=0;out[at++]=0;*bytes=at;return 0;
}
static int decode(const uint8_t *in,unsigned bytes,char out[260])
{
    if(bytes<2 || bytes%2 || in[bytes-1] || in[bytes-2])return -EINVAL;
    unsigned at=0;
    for(unsigned i=0;i+2<bytes;i+=2) {
        uint32_t c=in[i]+256u*in[i+1]; if(!c)return -EINVAL;
        if(c>=0xd800 && c<=0xdbff) {
            if(i+4>=bytes)return -EINVAL;
            uint32_t low=in[i+2]+256u*in[i+3];if(low<0xdc00 || low>0xdfff)return -EINVAL;
            c=65536+((c-0xd800)<<10)+(low-0xdc00);i+=2;
        } else if(c>=0xdc00 && c<=0xdfff)return -EINVAL;
        unsigned n=c<128 ? 1 : c<2048 ? 2 : c<65536 ? 3 : 4;
        if(at+n>=260)return -ENAMETOOLONG;
        if(n==1)out[at++]=(char)c;
        else { out[at++]=(char)((n==2 ? 0xc0 : n==3 ? 0xe0 : 0xf0)|(c>>(6*(n-1))));
            for(unsigned k=n-1;k;k--)out[at++]=(char)(0x80|((c>>(6*(k-1)))&63)); }
    }
    out[at]=0;return 0;
}
static int system_call(struct cp_font_services *s,unsigned action,const char *source,const char *leaf)
{
    struct ciuki_system_font r={.version=1,.size=sizeof(r),.action=action};
    if(source) { if(strlen(source)>=sizeof(r.source))return -ENAMETOOLONG;strcpy(r.source,source); }
    if(leaf) { if(strlen(leaf)>=sizeof(r.leaf))return -ENAMETOOLONG;strcpy(r.leaf,leaf); }
    return s->system(s->ctx,&r);
}
static const char *leaf(const char *p) { const char *b=strrchr(p,'/');return b ? b+1 : p; }
static const char *installed(struct cp_font_services *s) { return s->installed_dir ? s->installed_dir : "/WINDOWS/FONTS"; }
static int external_path(struct cp_font_services *s,const char *value,char out[260])
{
    unsigned drive=(unsigned char)value[0]|32;
    if(drive>='a' && drive<='z' && drive!='c' && value[1]==':' && (value[2]=='/' || value[2]=='\\')) {
        if(strlen(value)+5>=260)return -ENAMETOOLONG;
        snprintf(out,260,"/mnt/%c%s",drive,value+2);
        for(char *p=out;*p;p++)if(*p=='\\')*p='/';
        return 0;
    }
    return s->native_path(value,out,260);
}
static int set(struct cp_font_services *s,uint32_t key,const char *name,const char *value,struct reply *r)
{ uint8_t data[1040];unsigned n=0;int e=encode(value,data,&n);return e ? e : call(s,W32R_SET,key,name,data,n,0,r); }
int cp_font_service_install(struct cp_font_services *s,const char *source,int copy)
{
    int e=system_call(s,CIUKI_SYSTEM_FONT_AUTHORIZE,NULL,NULL);if(e)return e;
    if(!source || source[0]!='/' || strlen(source)>=260 || strlen(leaf(source))>=128)return -EINVAL;
    size_t length=strlen(source);if(length<5 || strcasecmp(source+length-4,".ttf"))return -EINVAL;
    struct ciuki_font_face *face=NULL; struct ciuki_font_metrics m;
    if(ciuki_font_open(source,&face))return -errno;
    e=ciuki_font_get_metrics(face,&m) ? -errno : 0;ciuki_font_close(face);if(e)return e;
    char name[160],value[260];
    int named=snprintf(name,sizeof(name),"%s%s%s (TrueType)",m.family,!strcmp(m.style,"Regular") ? "" : " ",!strcmp(m.style,"Regular") ? "" : m.style);
    if(named<0 || (size_t)named>=sizeof(name))return -ENAMETOOLONG;
    if(copy)snprintf(value,sizeof(value),"%s",leaf(source));
    else if((e=s->windows_path(source,value,sizeof(value))))return e;
    struct reply *r=calloc(1,sizeof(*r));if(!r)return -ENOMEM;
    uint32_t key=0;
    e=call(s,W32R_CREATE,W32R_HKLM,NULL,NULL,0,0,r);if(!e)key=r->r.key;
    if(!e) { e=call(s,W32R_QUERY,key,name,NULL,0,0,r); if(!e)e=-EEXIST;else if(e==-ENOENT)e=0; }
    int copied=0,registered=0;
    if(!e) { e=system_call(s,copy ? CIUKI_SYSTEM_FONT_INSTALL : CIUKI_SYSTEM_FONT_CHECK,source,copy ? leaf(source) : NULL);copied=!e && copy; }
    if(!e) { e=set(s,key,name,value,r);registered=!e; }
    if(!e)e=call(s,W32R_FLUSH,key,NULL,NULL,0,0,r);
    if(e) {
        int rollback=0;
        if(registered) {
            rollback=call(s,W32R_DELETE_VALUE,key,name,NULL,0,0,r);
            if(!rollback)rollback=call(s,W32R_FLUSH,key,NULL,NULL,0,0,r);
        }
        if(!rollback && copied)rollback=system_call(s,CIUKI_SYSTEM_FONT_REMOVE,NULL,leaf(source));
        if(rollback)e=rollback;
    }
    if(!e)e=system_call(s,CIUKI_SYSTEM_FONT_NOTIFY,NULL,NULL);
    if(key)(void)call(s,W32R_CLOSE,key,NULL,NULL,0,0,r);
    free(r);return e;
}
int cp_font_service_remove(struct cp_font_services *s,const struct cp_font_entry *font)
{
    int e=system_call(s,CIUKI_SYSTEM_FONT_AUTHORIZE,NULL,NULL);if(e)return e;
    if(!font || !font->installed || !font->registration[0])return -EBUSY;
    struct reply *r=calloc(1,sizeof(*r));if(!r)return -ENOMEM;
    uint32_t key=0;char value[260],native[260];
    e=call(s,W32R_CREATE,W32R_HKLM,NULL,NULL,0,0,r);if(!e)key=r->r.key;
    if(!e)e=call(s,W32R_QUERY,key,font->registration,NULL,0,0,r);
    if(!e)e=r->r.type!=1 ? -EINVAL : decode(r->bytes,r->r.data_bytes,value);
    int copied=!e && !strchr(value,'/') && !strchr(value,'\\') && !strchr(value,':');
    if(!e && copied) { int n=snprintf(native,sizeof(native),"%s/%s",installed(s),value);if(n<0 || n>=260)e=-ENAMETOOLONG; }
    else if(!e)e=external_path(s,value,native);
    if(!e && strcasecmp(native,font->path))e=-EAGAIN;
    if(!e)e=call(s,W32R_DELETE_VALUE,key,font->registration,NULL,0,0,r);
    if(!e) {
        e=call(s,W32R_FLUSH,key,NULL,NULL,0,0,r);
        if(!e && copied)e=system_call(s,CIUKI_SYSTEM_FONT_REMOVE,NULL,value);
        if(e) {
            if(set(s,key,font->registration,value,r) || call(s,W32R_FLUSH,key,NULL,NULL,0,0,r))e=-EIO;
        }
        if(!e)e=system_call(s,CIUKI_SYSTEM_FONT_NOTIFY,NULL,NULL);
    }
    if(key)(void)call(s,W32R_CLOSE,key,NULL,NULL,0,0,r);
    free(r);return e;
}
int cp_font_service_catalog(struct cp_font_services *s,struct cp_font_entry *out,unsigned cap)
{
    struct reply *r=calloc(1,sizeof(*r));if(!r)return -ENOMEM;
    int e=call(s,W32R_OPEN,W32R_HKLM,NULL,NULL,0,0,r);uint32_t key=e ? 0 : r->r.key;
    if(e==-ENOENT) { free(r);return 0; }
    unsigned used=0;
    for(unsigned i=0;!e && i<256;i++) {
        e=call(s,W32R_ENUM_VALUE,key,NULL,NULL,0,i,r);if(e==-ENOENT) { e=0;break; }if(e)break;
        if(used==cap)break;
        struct cp_font_entry f={.installed=1};char value[260];
        if(r->r.name_bytes>=sizeof(f.registration) || r->r.type!=1 ||
           decode(r->bytes+r->r.name_bytes+1,r->r.data_bytes,value))continue;
        strcpy(f.registration,(char *)r->bytes);
        if(!strchr(value,'/') && !strchr(value,'\\') && !strchr(value,':')) {
            if(strlen(value)>=sizeof(f.file))continue;
            int n=snprintf(f.path,sizeof(f.path),"%s/%s",installed(s),value);if(n<0 || n>=260)continue;
        } else if(external_path(s,value,f.path))continue;
        if(strlen(leaf(f.path))>=sizeof(f.file))continue;
        strcpy(f.file,leaf(f.path));
        struct ciuki_font_face *face=NULL;struct ciuki_font_metrics m;
        if(!ciuki_font_open(f.path,&face)) {
            if(!ciuki_font_get_metrics(face,&m)) { strcpy(f.family,m.family);strcpy(f.style,m.style); }
            ciuki_font_get_classification(face,&f.classification);
            ciuki_font_close(face);
        }
        if(!f.family[0])snprintf(f.family,sizeof(f.family),"%.63s",f.registration);
        out[used++]=f;
    }
    if(key)(void)call(s,W32R_CLOSE,key,NULL,NULL,0,0,r);
    free(r);return e ? e : (int)used;
}
