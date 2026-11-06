/* SPDX-License-Identifier: MIT. Independently encoded from the CLP layout;
 * ReactOS clipbrd/fileutils.c is a research reference, no code is copied. */
#include "clipfile.h"
#include "clipboard.h"
#include "clipstore.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>
static unsigned get16(const unsigned char *p) { return p[0]|((unsigned)p[1]<<8); }
static void put16(unsigned char *p, unsigned v) { p[0]=v; p[1]=v>>8; }
static int byte_format(unsigned f)
{ return (f>=1 && f<=17) || f==0x81 || f==0x82 || f==0x83 || f==0x8e || (f>=0x200 && f<=0x2ff) || (f>=0xc000 && f<=0xffff); }
/* CLP's CF_BITMAP stores a BITMAP descriptor followed by the device bits.
 * Convert that pointer-free representation to the shared DIB transport.
 * Accept the Win16 and Win32 descriptors; never dereference bmBits. */
static int bitmap_dib(const unsigned char *b,unsigned n,const unsigned char *palette,unsigned pn,void **out,uint32_t *bytes)
{
    if(n<14)return -EINVAL;
    unsigned header=24,w=n>=24?desk_get32(b+4):0,h=n>=24?desk_get32(b+8):0;
    unsigned stride=n>=24?desk_get32(b+12):0,planes=n>=24?get16(b+16):0,bpp=n>=24?get16(b+18):0;
    if(!w || w>4096 || !h || h>4096){header=14;w=get16(b+2);h=get16(b+4);stride=get16(b+6);planes=b[8];bpp=b[9];}
    if(!w || w>4096 || !h || h>4096 || planes!=1 ||
       (bpp!=1 && bpp!=4 && bpp!=8 && bpp!=16 && bpp!=24 && bpp!=32))return -EINVAL;
    unsigned row=(w*bpp+7)/8,dibstride=(w*bpp+31)/32*4,colors=bpp<=8?1u<<bpp:0;
    if(stride<row || stride>(n-header)/h || dibstride>(DESK_CLIP_ITEM_MAX-40-colors*4)/h)return -EINVAL;
    unsigned entries=0;
    if(palette && pn>=4 && get16(palette)==0x300){entries=get16(palette+2);if(entries>256 || entries>(pn-4)/4)return -EINVAL;}
    if(colors>2 && entries<colors)return -ENOTSUP; /* a DDB without its device palette cannot supply its colours */
    uint32_t size=40+colors*4+dibstride*h;unsigned char *dib=calloc(1,size);if(!dib)return -ENOMEM;
    desk_put32(dib,40);desk_put32(dib+4,w);desk_put32(dib+8,h);put16(dib+12,1);put16(dib+14,bpp);desk_put32(dib+20,dibstride*h);desk_put32(dib+32,colors);
    for(unsigned i=0;i<colors;i++){
        if(entries>i){dib[40+4*i]=palette[4+4*i+2];dib[41+4*i]=palette[4+4*i+1];dib[42+4*i]=palette[4+4*i];}
        else if(i==1)dib[40+4*i]=dib[41+4*i]=dib[42+4*i]=255;
    }
    for(unsigned y=0;y<h;y++)memcpy(dib+40+colors*4+y*dibstride,b+header+y*stride,row);
    *out=dib;*bytes=size;return 0;
}
int du_clip_export(void **out, uint32_t *bytes)
{
    struct desk_clip_wire q; int e=du_clip_open(); if (e) return e;
    e=du_clip_query(&q);
    void *items[DESK_CLIP_FORMATS_MAX]={0}; uint32_t sizes[DESK_CLIP_FORMATS_MAX]={0},formats[DESK_CLIP_FORMATS_MAX]={0};
    char (*names)[79]=calloc(DESK_CLIP_FORMATS_MAX,79); unsigned count=0,total=0;int wide_names=0;
    if (!names) e=-ENOMEM;
    for (unsigned i=0;!e && i<q.count;i++) {
        unsigned f=q.formats[i];
        if (f==2 || f==0x80) continue; /* DIB carries the bitmap; callbacks are process-local. */
        if (!byte_format(f)) continue;
        if (count==DESK_CLIP_FORMATS_MAX) { e=-ENOMEM; break; }
        if (f>=0xc000) {
            struct desk_clip_wire w={.op=DESK_CLIP_NAME,.format=f},r; void *unused=NULL;
            e=du_clip_call(&w,NULL,&r,&unused); free(unused);
            if (e) break;
            if (r.count>78) { e=-EINVAL; break; }
            for(unsigned k=0;k<r.count;k++)if((unsigned char)r.name[k]>=128)wide_names=1;
            memcpy(names[count],r.name,r.count);
        }
        e=du_clip_get(f,&items[count],&sizes[count]); if (e) break;
        /* CLP stores CF_METAFILEPICT as the Win16 METAFILEPICT16 header
         * (mm, xExt, yExt, hMF) followed by the WMF bits, not our 32-bit
         * wrapper. Extents that do not fit 16 bits keep the bare WMF bits. */
        if((f==3 || f==0x83) && sizes[count]>=30){
            unsigned char *m=items[count];
            if(desk_get32(m)>=1 && desk_get32(m)<=8 && get16(m+14)==9){
                int32_t xe=(int32_t)desk_get32(m+4),ye=(int32_t)desk_get32(m+8);
                if(xe>=-32768 && xe<=32767 && ye>=-32768 && ye<=32767){
                    put16(m+4,desk_get32(m));put16(m+6,(unsigned)xe&0xffffu);put16(m+8,(unsigned)ye&0xffffu);put16(m+10,0);
                    memmove(m,m+4,sizes[count]-4);sizes[count]-=4;
                }else{memmove(m,m+12,sizes[count]-12);sizes[count]-=12;}
            }
        }
        if (sizes[count]>DESK_CLIP_BYTES_MAX-total) { e=-ENOMEM; break; }
        total+=sizes[count]; formats[count++]=f;
    }
    int closed=du_clip_close(); if (!e) e=closed;
    /* An owner callback has no file representation. Do not silently save
     * an empty clipboard when no durable fallback format was supplied. */
    if(!e && q.count && !count)e=-ENOTSUP;
    unsigned char *b=NULL;
    if (!e) {
        unsigned record=wide_names?172:89,offset=4+record*count;
        b=calloc(1,offset+total);if(!b)e=-ENOMEM;
        else{
            put16(b,wide_names?0xc351:0xc350);put16(b+2,count);
            for(unsigned i=0;i<count;i++){
                unsigned char *h=b+4+record*i;unsigned start=wide_names?12:10;
                if(wide_names)desk_put32(h,formats[i]);else put16(h,formats[i]);
                desk_put32(h+(wide_names?4:2),sizes[i]);desk_put32(h+(wide_names?8:6),offset);
                if(wide_names){
                    void *name=NULL;uint32_t length=0;
                    e=clip_text_encode(names[i],strlen(names[i]),&name,&length);
                    if(!e && length<=158)memcpy(h+start,name,length);else if(!e)e=-EINVAL;
                    free(name);if(e)break;
                }else memcpy(h+start,names[i],79);
                if(sizes[i])memcpy(b+offset,items[i],sizes[i]);offset+=sizes[i];
            }
            if(!e){*out=b;*bytes=offset;}else free(b);
        }
    }
    for (unsigned i=0;i<DESK_CLIP_FORMATS_MAX;i++) free(items[i]);
    free(names); return e;
}
int du_clip_import(const void *data,uint32_t bytes)
{
    const unsigned char *b=data;
    if(!b || bytes<4 || bytes>DESK_CLIP_BYTES_MAX+4+172*DESK_CLIP_FORMATS_MAX)return -EINVAL;
    unsigned signature=get16(b),wide=signature==0xc351 || signature==0xc352;
    if(signature!=0xc350 && !wide)return -EINVAL;
    unsigned record=wide?172:89,count=get16(b+2),total=0;
    if(count>DESK_CLIP_FORMATS_MAX || bytes<4+record*count)return -EINVAL;
    unsigned formats[DESK_CLIP_FORMATS_MAX];
    for(unsigned i=0;i<count;i++){
        const unsigned char *h=b+4+record*i;unsigned f=wide?desk_get32(h):get16(h);
        unsigned n=desk_get32(h+(wide?4:2)),offset=desk_get32(h+(wide?8:6));
        if(!byte_format(f) || offset<4+record*count || offset>bytes || n>bytes-offset ||
           n>DESK_CLIP_ITEM_MAX || n>DESK_CLIP_BYTES_MAX-total)return -EINVAL;
        total+=n;
        if(f>=0xc000){
            char *utf8=NULL;const char *name=(const char *)h+10;
            if(wide){
                unsigned chars=0;while(chars<79 && get16(h+12+chars*2))chars++;
                if(!chars || chars==79)return -EINVAL;
                int e=clip_text_decode(h+12,(chars+1)*2,&utf8);if(e)return e;name=utf8;
            }else{
                if(!memchr(name,0,79) || !*name)return -EINVAL;
                int e=clip_text_decode_ansi(name,strlen(name)+1,&utf8);if(e)return e;name=utf8;
            }
            int registered=du_clip_register(name);free(utf8);if(registered<0)return registered;f=(unsigned)registered;
        }
        for(unsigned j=0;j<i;j++){
            const unsigned char *h2=b+4+record*j;unsigned start=desk_get32(h2+(wide?8:6)),size=desk_get32(h2+(wide?4:2));
            if(formats[j]==f || (offset<start+size && start<offset+n))return -EINVAL;
        }
        if((f==1 || f==7) && (!n || b[offset+n-1]))return -EINVAL;
        if(f==13 && (n<2 || (n&1) || b[offset+n-1] || b[offset+n-2]))return -EINVAL;
        if(f==16 && n!=4)return -EINVAL;
        formats[i]=f;
    }
    void *converted[DESK_CLIP_FORMATS_MAX]={0};uint32_t converted_bytes[DESK_CLIP_FORMATS_MAX]={0};
    const unsigned char *palette=NULL;unsigned palette_bytes=0;int has_dib=0,e=0;
    for(unsigned i=0;i<count;i++){
        const unsigned char *h=b+4+record*i;
        if(formats[i]==9){palette=b+desk_get32(h+(wide?8:6));palette_bytes=desk_get32(h+(wide?4:2));}
        if(formats[i]==8)has_dib=1;
    }
    unsigned stored=0,has_text=0,has_locale=0;total=0;
    for(unsigned i=0;!e && i<count;i++){
        const unsigned char *h=b+4+record*i;unsigned offset=desk_get32(h+(wide?8:6)),n=desk_get32(h+(wide?4:2));
        if((formats[i]==2 || formats[i]==0x82) && has_dib)continue;
        converted_bytes[i]=n;
        if(formats[i]==2 || formats[i]==0x82){
            e=bitmap_dib(b+offset,n,palette,palette_bytes,&converted[i],&converted_bytes[i]);
            if(e)break;
            formats[i]=8;
        }else if((formats[i]==3 || formats[i]==0x83) && n>=26 && get16(b+offset)>=1 && get16(b+offset)<=8 &&
                 (get16(b+offset+8)==1 || get16(b+offset+8)==2) && get16(b+offset+10)==9){
            /* METAFILEPICT16 header + WMF bits: keep mm and the extents. */
            if(n>DESK_CLIP_ITEM_MAX-4){e=-ENOMEM;break;}
            unsigned char *wrapped=calloc(1,n+4);if(!wrapped){e=-ENOMEM;break;}
            desk_put32(wrapped,get16(b+offset));
            desk_put32(wrapped+4,(uint32_t)(int32_t)(int16_t)get16(b+offset+2));
            desk_put32(wrapped+8,(uint32_t)(int32_t)(int16_t)get16(b+offset+4));
            memcpy(wrapped+12,b+offset+8,n-8);
            converted[i]=wrapped;converted_bytes[i]=n+4;
        }else if((formats[i]==3 || formats[i]==0x83) && n>=18 &&
                 (get16(b+offset)==1 || get16(b+offset)==2) && get16(b+offset+2)==9){
            if(n>DESK_CLIP_ITEM_MAX-12){e=-ENOMEM;break;}
            unsigned char *wrapped=calloc(1,n+12);if(!wrapped){e=-ENOMEM;break;}
            desk_put32(wrapped,8);memcpy(wrapped+12,b+offset,n);
            converted[i]=wrapped;converted_bytes[i]=n+12;
        }
        /* Check the stored representation, including all simultaneous
         * conversions. Raw file sizes do not bound wrapper/DIB expansion. */
        if(converted_bytes[i]>DESK_CLIP_ITEM_MAX || converted_bytes[i]>DESK_CLIP_BYTES_MAX-total){e=-ENOMEM;break;}
        for(unsigned j=0;j<i;j++)if(formats[j]==formats[i]){e=-EINVAL;break;}
        total+=converted_bytes[i];stored++;
        if(formats[i]==1 || formats[i]==7 || formats[i]==13)has_text=1;
        if(formats[i]==16)has_locale=1;
    }
    /* The store adds CF_LOCALE on Close for text lacking an explicit locale. */
    if(!e && has_text && !has_locale && (stored==DESK_CLIP_FORMATS_MAX || total>DESK_CLIP_BYTES_MAX-4))e=-ENOMEM;
    if(e){for(unsigned i=0;i<count;i++)free(converted[i]);return e;}
    e=du_clip_open();if(e){for(unsigned i=0;i<count;i++)free(converted[i]);return e;}e=du_clip_empty();
    for(unsigned i=0;!e && i<count;i++){
        const unsigned char *h=b+4+record*i;unsigned offset=desk_get32(h+(wide?8:6));
        if((formats[i]==2 || formats[i]==0x82) && has_dib)continue;
        e=du_clip_put(formats[i],converted[i]?converted[i]:b+offset,converted_bytes[i]);
    }
    int closed=du_clip_close();for(unsigned i=0;i<count;i++)free(converted[i]);return e?e:closed;
}
