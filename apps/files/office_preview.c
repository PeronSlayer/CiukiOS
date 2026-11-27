/* SPDX-License-Identifier: MIT
 * Optional PIDSI_THUMBNAIL in Office OLE documents. See basic-dialog-shell-help.md.
 * No document content, macro or external provider is executed. Worker only. */
#include "office_preview.h"
#include "../wordpad/ole.h"
#include "../libdeskui/metafile.h"
#include "../libdeskui/clipstore.h"
#include <stdlib.h>
#include <string.h>

static uint32_t le32(const unsigned char *p)
{ return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24; }
static unsigned le16(const unsigned char *p) { return p[0]|(unsigned)p[1]<<8; }
static int wmf_header(const unsigned char *p,size_t n,unsigned at)
{ return n>=at+18 && (le16(p+at)==1 || le16(p+at)==2) && le16(p+at+2)==9; }
static uint32_t *presentation(const unsigned char *p,size_t n,
                             uint32_t *(*raster)(const unsigned char *,size_t))
{
    if (n<16 || le32(p)!=0x47) return NULL; /* VT_CF including zero padding */
    uint32_t cb=le32(p+4);
    if (cb<8 || cb>n-8 || le32(p+8)!=UINT32_MAX) return NULL;
    unsigned format=le32(p+12); p+=16; n=cb-8;
    if (format==0x333) return raster(p,n); /* MS-OSHARED CF_JPEG */
    uint32_t *pixels=NULL; unsigned w=0,h=0;
    int error;
    if (format==8) {
        if (n<40 || le32(p)<40) return NULL;
        int32_t width=(int32_t)le32(p+4),height=(int32_t)le32(p+8);
        uint64_t rows=height<0 ? (uint64_t)-(int64_t)height : (uint64_t)height;
        if (width<=0 || !rows || rows>2048 || width>2048 || (uint64_t)width*rows>DU_META_PIXELS) return NULL;
        error=clip_dib_decode(p,(uint32_t)n,&pixels,&w,&h);
    } else if (format==3 && wmf_header(p,n,8)) {
        error=du_metafile_render(0,p+8,n-8,(int)le16(p),(int16_t)le16(p+2),(int16_t)le16(p+4),&pixels,&w,&h);
    } else if (format==3 && wmf_header(p,n,16)) {
        error=du_metafile_render(0,p+16,n-16,(int32_t)le32(p),(int32_t)le32(p+4),(int32_t)le32(p+8),&pixels,&w,&h);
    } else if (format==3 || format==14) error=du_metafile_render(format,p,n,0,0,0,&pixels,&w,&h);
    else return NULL;
    if (error) return NULL;
    uint32_t *out=calloc(64*64,sizeof(*out));
    if (out && w && h) {
        unsigned dw=64,dh=64;
        if (w>h) dh=h*64/w; else dw=w*64/h;
        if (!dw) dw=1;
        if (!dh) dh=1;
        for (unsigned y=0;y<dh;y++) for (unsigned x=0;x<dw;x++)
            out[((64-dh)/2+y)*64+(64-dw)/2+x]=0xff000000u|pixels[(size_t)(y*h/dh)*w+x*w/dw];
    }
    free(pixels); return out;
}
uint32_t *files_office_thumbnail(const void *bytes,size_t length,
                               uint32_t *(*raster)(const unsigned char *,size_t))
{
    if (!bytes || !raster || length>4u*1024u*1024u) return NULL;
    struct wp_ole ole;
    if (wp_ole_open(&ole,bytes,length)) return NULL;
    unsigned char *stream=NULL; size_t n=0;
    int error=wp_ole_read(&ole,"\005SummaryInformation",&stream,&n);
    wp_ole_close(&ole);
    uint32_t *out=NULL;
    static const unsigned char summary[16]={0xe0,0x85,0x9f,0xf2,0xf9,0x4f,0x68,0x10,0xab,0x91,8,0,0x2b,0x27,0xb3,0xd9};
    if (error || n<48 || stream[0]!=0xfe || stream[1]!=0xff) goto done;
    unsigned sets=le32(stream+24);
    if (!sets || sets>2 || sets>(n-28)/20) goto done;
    for (unsigned s=0;s<sets;s++) {
        const unsigned char *desc=stream+28+20*s;
        if (memcmp(desc,summary,16)) continue;
        unsigned at=le32(desc+16);
        if (at<28+20*sets || at>n || n-at<8) break;
        const unsigned char *set=stream+at;
        unsigned size=le32(set),count=le32(set+4);
        if (size<8 || size>n-at || count>(size-8)/8) break;
        unsigned begin=8+8*count;
        for (unsigned i=0;i<count;i++) if (le32(set+8+8*i)==17) {
            unsigned off=le32(set+12+8*i),end=size;
            if (off<begin || off>=size || off%4) break;
            for (unsigned j=0;j<count;j++) {
                unsigned other=le32(set+12+8*j);
                if (other>off && other<end) end=other;
            }
            out=presentation(set+off,end-off,raster); break;
        }
        break;
    }
done:
    free(stream); return out;
}
