/* OLE1 interchange and an EMF presentation enter one immutable RTF object.
 * SPDX-License-Identifier: MIT */
#include "objects.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>
static uint32_t read32(const uint8_t *p)
{return p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
int wp_object_result(const void *data,size_t bytes,const void *image,size_t image_bytes,struct wp_pic **out)
{
    if(!out)return -EINVAL;*out=NULL;
    if(!data||!image||bytes<16||image_bytes<88)return -EINVAL;
    if(bytes>(16u<<20)||image_bytes>(16u<<20))return -EFBIG;
    const uint8_t *b=data,*emf=image;unsigned n=read32(b+8);
    if(read32(b)!=0x501||(read32(b+4)!=1&&read32(b+4)!=2)||n<2||n>32||n>bytes-12||b[12+n-1]||memchr(b+12,0,n-1))return -EINVAL;
    for(unsigned i=0;i<n-1;i++)if(b[12+i]<32||b[12+i]>=127)return -ENOTSUP;
    if(read32(emf)!=1||read32(emf+4)<88||read32(emf+4)>image_bytes||read32(emf+40)!=0x464d4520||read32(emf+48)!=image_bytes)return -EINVAL;
    struct wp_pic *p=wp_pic_from_metafile(14,image,image_bytes);if(!p)return -ENOMEM;
    p->objdata=malloc(bytes);if(!p->objdata){wp_pic_unref(p);return -ENOMEM;}
    memcpy(p->objdata,data,bytes);p->objlen=(uint32_t)bytes;p->objkind=read32(b+4)==1?WP_OBJ_LINK:WP_OBJ_EMB;memcpy(p->cls,b+12,n);
    int64_t w=(int64_t)(int32_t)read32(emf+32)-(int32_t)read32(emf+24);
    int64_t h=(int64_t)(int32_t)read32(emf+36)-(int32_t)read32(emf+28);
    if(w<=0||h<=0||w>54186||h>54186){wp_pic_unref(p);return -EFBIG;}
    p->goalw=(int32_t)(w*1440/2540);p->goalh=(int32_t)(h*1440/2540);
    *out=p;return 0;
}

int wp_object_result_kind(const void *data,size_t bytes,const void *image,size_t image_bytes,unsigned kind,struct wp_pic **out)
{
    if(!out)return -EINVAL;*out=NULL;
    if(kind!=WP_OBJ_EMB&&kind!=WP_OBJ_LINK&&kind!=WP_OBJ_AUTLINK)return -EINVAL;
    int e=wp_object_result(data,bytes,image,image_bytes,out);
    if(!e)(*out)->objkind=(uint8_t)kind;
    return e;
}
