/* SPDX-License-Identifier: MIT. Real self-contained media objects, not file drops.
 * CFB v3, regular-sector CiukiMedia stream; OLE1 wrapper for RTF containers.
 * All metadata integers are little endian; the class is project-owned. */
#include <unistd.h>
#include "mediaobj.h"
/* Keep the persistence codec independent of the toolkit wire/ABI headers. */
extern int du_clip_register(const char *);
extern int du_clip_open(void),du_clip_close(void),du_clip_empty(void);
extern int du_clip_put(unsigned,const void *,uint32_t);
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static uint32_t mo_u32(const uint8_t *p){return p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static void mo_p32(uint8_t *p,uint32_t v){for(unsigned i=0;i<4;i++)p[i]=(uint8_t)(v>>(8*i));}
static void mo_p16(uint8_t *p,unsigned v){p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8);}
int du_media_parse(const void *data,uint32_t n,struct du_media_view *v)
{
    const uint8_t *p=data;
    if(!p || !v || n<DU_MEDIA_HEADER || n>DU_MEDIA_MAX || memcmp(p,"CIUKMED1",8) || mo_u32(p+8)!=1 ||
       mo_u32(p+12)>2 || mo_u32(p+20)<mo_u32(p+16) || mo_u32(p+24)>1 ||
       mo_u32(p+28)!=n-DU_MEDIA_HEADER || !memchr(p+32,0,224))return -EINVAL;
    *v=(struct du_media_view){mo_u32(p+12),mo_u32(p+16),mo_u32(p+20),mo_u32(p+24),(const char *)p+32,p+256,n-256};
    if(!v->bytes)return -EINVAL;
    return 0;
}
int du_media_pack(unsigned kind,unsigned in,unsigned out,unsigned scale,const char *source,const void *media,uint32_t n,void **result,uint32_t *bytes)
{
    if(!result || !bytes || !media || !n || n>DU_MEDIA_MAX-DU_MEDIA_HEADER || kind>2 || in>out || scale>1 || !source || strlen(source)>=224)return -EINVAL;
    uint8_t *p=calloc(1,256u+n);if(!p)return -ENOMEM;
    memcpy(p,"CIUKMED1",8);mo_p32(p+8,1);mo_p32(p+12,kind);mo_p32(p+16,in);mo_p32(p+20,out);mo_p32(p+24,scale);mo_p32(p+28,n);
    memcpy(p+32,source,strlen(source));memcpy(p+256,media,n);*result=p;*bytes=256u+n;return 0;
}
int du_media_read(const char *path,void **out,uint32_t *bytes)
{
    *out=NULL;*bytes=0;FILE *f=fopen(path,"rb");if(!f)return -errno;
    int e=0;if(fseek(f,0,SEEK_END))e=-EIO;long size=e?-1:ftell(f);
    if(size<=0 || size>(long)DU_MEDIA_MAX)e=size>(long)DU_MEDIA_MAX?-EFBIG:-EINVAL;
    uint8_t *p=e?NULL:malloc((size_t)size);if(!e && !p)e=-ENOMEM;
    if(!e && (fseek(f,0,SEEK_SET) || fread(p,1,(size_t)size,f)!=(size_t)size))e=-EIO;
    if(fclose(f) && !e)e=-EIO;
    if(e){free(p);return e;}*out=p;*bytes=(uint32_t)size;return 0;
}
int du_media_temp(const void *p,uint32_t n,char *path,size_t cap)
{
    const char *dir=getenv("TMPDIR");if(!dir || !*dir)dir="/tmp";
    int count=snprintf(path,cap,"%s/ciuki-media-XXXXXX",dir);if(count<0 || (size_t)count>=cap)return -ENAMETOOLONG;
    int fd=mkstemp(path);if(fd<0)return -errno;
    uint32_t off=0;int e=0;
    while(off<n){ssize_t r=write(fd,(const uint8_t *)p+off,n-off);if(r<0 && errno==EINTR)continue;if(r<=0){e=r<0?-errno:-EIO;break;}off+=(uint32_t)r;}
    if(!e && fsync(fd))e=-errno;if(close(fd) && !e)e=-errno;if(e)unlink(path);return e;
}
static void mo_name(uint8_t *d,const char *name,unsigned type,uint32_t start,uint32_t size)
{
    size_t n=strlen(name);for(size_t i=0;i<n;i++)mo_p16(d+2*i,(uint8_t)name[i]);mo_p16(d+64,(unsigned)(n+1)*2);
    d[66]=(uint8_t)type;d[67]=1;mo_p32(d+68,0xffffffffu);mo_p32(d+72,0xffffffffu);mo_p32(d+76,type==5?1:0xffffffffu);
    mo_p32(d+116,start);mo_p32(d+120,size);
}
int du_media_cfb(const void *data,uint32_t n,void **out,uint32_t *bytes)
{
    struct du_media_view v;if(du_media_parse(data,n,&v))return -EINVAL;
    uint32_t logical=n<4096?4096:n,stream=(logical+511)/512,fats=1,difats=0;
    for(;;){uint32_t want=(stream+1+fats+difats+127)/128,df=want>109?(want-109+126)/127:0;
        if(want==fats && df==difats)break;fats=want;difats=df;}
    uint32_t sectors=stream+1+fats+difats,total=(sectors+1)*512;
    uint8_t *p=calloc(1,total);if(!p)return -ENOMEM;
    const uint8_t sig[]={0xd0,0xcf,0x11,0xe0,0xa1,0xb1,0x1a,0xe1};memcpy(p,sig,8);
    mo_p16(p+24,0x3e);mo_p16(p+26,3);mo_p16(p+28,0xfffe);mo_p16(p+30,9);mo_p16(p+32,6);
    mo_p32(p+44,fats);mo_p32(p+48,stream);mo_p32(p+56,4096);mo_p32(p+60,0xfffffffeu);mo_p32(p+68,difats?stream+1+fats:0xfffffffeu);mo_p32(p+72,difats);
    for(unsigned i=0;i<109;i++)mo_p32(p+76+4*i,i<fats?stream+1+i:0xffffffffu);
    memcpy(p+512,data,n);
    uint8_t *dir=p+512u*(stream+1);mo_name(dir,"Root Entry",5,0xfffffffeu,0); /* l10n-ignore */
    /* {30CA9421-2D40-4B8E-9123-4349554B494D}, project-owned media server. */
    const uint8_t cls[]={0x21,0x94,0xca,0x30,0x40,0x2d,0x8e,0x4b,0x91,0x23,0x43,0x49,0x55,0x4b,0x49,0x4d};memcpy(dir+80,cls,16);
    mo_name(dir+128,"CiukiMedia",2,0,logical);
    uint8_t *fat=p+512u*(stream+2);memset(fat,0xff,(size_t)fats*512);
    for(uint32_t i=0;i<stream;i++)mo_p32(fat+4*i,i+1<stream?i+1:0xfffffffeu);
    mo_p32(fat+4*stream,0xfffffffeu);for(uint32_t i=0;i<fats;i++)mo_p32(fat+4*(stream+1+i),0xfffffffdu);
    for(uint32_t d=0;d<difats;d++){
        uint8_t *df=p+512u*(stream+2+fats+d);memset(df,0xff,512);
        for(unsigned k=0;k<127;k++){uint32_t fi=109+d*127+k;if(fi<fats)mo_p32(df+4*k,stream+1+fi);}
        mo_p32(df+508,d+1<difats?stream+2+fats+d:0xfffffffeu);mo_p32(fat+4*(stream+1+fats+d),0xfffffffcu);
    }
    *out=p;*bytes=total;return 0;
}
int du_media_ole1(const void *data,uint32_t n,void **out,uint32_t *bytes)
{
    struct du_media_view v;if(du_media_parse(data,n,&v))return -EINVAL;
    const char cls[]=DU_MEDIA_CLASS;uint32_t h=8+4+sizeof(cls)+4+4+4,total=h+n+28+44;
    uint8_t *p=calloc(1,total);if(!p)return -ENOMEM;
    mo_p32(p,0x501);mo_p32(p+4,2);mo_p32(p+8,sizeof(cls));memcpy(p+12,cls,sizeof(cls));mo_p32(p+h-4,n);memcpy(p+h,data,n);
    uint8_t *q=p+h+n;mo_p32(q,0x501);mo_p32(q+4,5);mo_p32(q+8,4);memcpy(q+12,"DIB",4);mo_p32(q+16,1);mo_p32(q+20,0xffffffffu);mo_p32(q+24,44);
    mo_p32(q+28,40);mo_p32(q+32,1);mo_p32(q+36,1);mo_p16(q+40,1);mo_p16(q+42,24);q[68]=0x80;q[69]=0x40;q[70]=0x20;
    *out=p;*bytes=total;return 0;
}
int du_media_from_ole1(const void *data,uint32_t n,const void **out,uint32_t *bytes)
{
    const uint8_t *p=data;uint32_t off=8;if(!p || n<12 || mo_u32(p+4)!=2)return -EINVAL;
    for(unsigned i=0;i<3;i++){if(off>n-4)return -EINVAL;uint32_t size=mo_u32(p+off);off+=4;if(size>n-off)return -EINVAL;
        if(!i && (size!=sizeof(DU_MEDIA_CLASS) || memcmp(p+off,DU_MEDIA_CLASS,size)))return -ENOTSUP;off+=size;}
    if(off>n-4)return -EINVAL;uint32_t size=mo_u32(p+off);off+=4;if(size>n-off)return -EINVAL;
    uint32_t end=off+size;if(end>n || n-end<72 || mo_u32(p+end+4)!=5 || mo_u32(p+end+8)!=4 ||
       memcmp(p+end+12,"DIB",4) || mo_u32(p+end+24)!=44)return -EINVAL;
    struct du_media_view v;int e=du_media_parse(p+off,size,&v);if(e)return e;*out=p+off;*bytes=size;return 0;
}
int du_media_rtf(const void *data,uint32_t n,void **out,uint32_t *bytes)
{
    void *ole=NULL;uint32_t size=0;int e=du_media_ole1(data,n,&ole,&size);if(e)return e;
    const char head[]="{\\rtf1\\ansi{\\object\\objemb{\\*\\objclass " DU_MEDIA_CLASS "}\\objw2540\\objh1270{\\*\\objdata\n";
    size_t cap=sizeof(head)+(size_t)size*2+8;char *p=malloc(cap);if(!p){free(ole);return -ENOMEM;}
    size_t at=sizeof(head)-1;memcpy(p,head,at);static const char hex[]="0123456789abcdef";
    for(uint32_t i=0;i<size;i++){unsigned c=((uint8_t *)ole)[i];p[at++]=hex[c>>4];p[at++]=hex[c&15];}
    memcpy(p+at,"}}}",4);at+=3;free(ole);*out=p;*bytes=(uint32_t)at+1;return 0;
}
int du_media_copy(const void *data,uint32_t n)
{
    struct du_media_view v;int e=du_media_parse(data,n,&v);if(e)return e;
    void *cfb=NULL;uint32_t cn=0;e=du_media_cfb(data,n,&cfb,&cn);
    int object=e?0:du_clip_register("Embedded Object"),private_id=e?0:du_clip_register("Ole Private Data"),descriptor=e?0:du_clip_register("Object Descriptor"); /* l10n-ignore */
    /* i386 Ole Private Data: FORMATETC entries use byte offsets, never native pointers.
     * Wine 10.0 ole32/clipboard.c set_clipboard_formats/get_priv_data are the interoperability reference. */
    uint8_t private_data[152]={0};mo_p32(private_data+4,sizeof(private_data));mo_p32(private_data+8,1);mo_p32(private_data+12,2);
    mo_p16(private_data+24,(unsigned)object);mo_p32(private_data+32,1);mo_p32(private_data+36,0xffffffffu);mo_p32(private_data+40,8);mo_p32(private_data+44,1);
    mo_p16(private_data+56,(unsigned)descriptor);mo_p32(private_data+64,1);mo_p32(private_data+68,0xffffffffu);mo_p32(private_data+72,1);mo_p32(private_data+76,1);
    /* Header + UTF-16 display name + maximum UTF-16 source, including both NULs. */
    uint8_t desc[52+sizeof("Media Clip")*2+(DU_MEDIA_HEADER-32)*2]={0};const uint8_t cls[]={0x21,0x94,0xca,0x30,0x40,0x2d,0x8e,0x4b,0x91,0x23,0x43,0x49,0x55,0x4b,0x49,0x4d}; /* l10n-ignore */
    uint32_t dn=52;memcpy(desc+4,cls,16);mo_p32(desc+20,1);mo_p32(desc+24,2540);mo_p32(desc+28,1270);mo_p32(desc+44,dn);
    const char name[]="Media Clip";for(unsigned i=0;i<sizeof(name);i++){mo_p16(desc+dn,(uint8_t)name[i]);dn+=2;} /* l10n-ignore */
    mo_p32(desc+48,dn);for(const uint8_t *s=(const void *)v.source;*s;s++){mo_p16(desc+dn,*s<128?*s:'?');dn+=2;}dn+=2;mo_p32(desc,dn);
    if(!e && (object<=0 || descriptor<=0 || private_id<=0))e=-EIO;
    if(!e)e=du_clip_open();
    if(!e){e=du_clip_empty();if(!e)e=du_clip_put((unsigned)object,cfb,cn);if(!e)e=du_clip_put((unsigned)descriptor,desc,dn);if(!e)e=du_clip_put((unsigned)private_id,private_data,sizeof(private_data));int end=du_clip_close();if(!e)e=end;}
    free(cfb);return e;
}
