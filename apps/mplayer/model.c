/* SPDX-License-Identifier: MIT */
#include "media.h"
#include <errno.h>
#include <string.h>
void mp_selection_open(struct mp_selection *s,uint32_t kind,uint32_t length)
{
    uint32_t rewind=s->rewind,repeat=s->repeat;
    *s=(struct mp_selection){.kind=kind,.length=length,.out=kind==MP_AVI && length?length-1:length,
        .rewind=rewind,.repeat=repeat};
}
int mp_mark(struct mp_selection *s,int out)
{
    if (!s->length || s->position>=s->length) return -ERANGE;
    if (out) { if(s->position<s->in || (s->kind!=MP_AVI && s->position==s->in))return -ERANGE; s->out=s->position; }
    else { if(s->position>s->out || (s->kind!=MP_AVI && s->position==s->out))return -ERANGE; s->in=s->position; }
    return 0;
}
uint32_t mp_pixel_position(uint32_t length,unsigned pixel,unsigned width)
{
    if(!length || width<2)return 0;
    if(pixel>=width)pixel=width-1;
    return (uint32_t)((uint64_t)(length-1)*pixel/(width-1));
}
/* UTF-8 path -> Windows UTF-16 DROPFILES, including removable volumes.
 * Reject malformed Unicode; never publish a truncated or relative filename. */
int mp_copy_reference(const struct mp_selection *s,const char *path,struct mp_reference *ref,
                      void *drop,size_t cap,size_t *used)
{
    if(!path || path[0]!='/' || strlen(path)>=MP_PATH || !s->length)return -EINVAL;
    char win[MP_PATH+4]; size_t at=0; const char *p=path;
    win[at++]='C';win[at++]=':';
    if(!strncmp(path,"/mnt/",5) && path[5]>='a' && path[5]<='z' && path[6]=='/'){
        win[0]=(char)(path[5]-'a'+'A');p=path+6;
    }
    while(*p) { if(*p=='\r'||*p=='\n')return -EINVAL;win[at++]=*p=='/'?'\\':*p;p++; }
    win[at]=0;
    if(cap<24)return -ENOSPC;
    uint8_t *b=drop;memset(b,0,cap);b[0]=20;b[16]=1;size_t n=20;
    for(p=win;*p;){
        uint32_t c=(uint8_t)*p++;unsigned more=0;uint32_t min=0;
        if(c>=0xc2 && c<=0xdf){c&=31;more=1;min=128;}
        else if(c>=0xe0 && c<=0xef){c&=15;more=2;min=2048;}
        else if(c>=0xf0 && c<=0xf4){c&=7;more=3;min=65536;}
        else if(c>=128)return -EINVAL;
        while(more--){unsigned v=(uint8_t)*p++;if((v&192)!=128)return -EINVAL;c=c<<6|(v&63);}
        if(c<min || c>0x10ffff || (c>=0xd800&&c<=0xdfff))return -EINVAL;
        if(n+8>cap)return -ENOSPC;
        if(c>=65536){uint32_t hi=0xd800+((c-65536)>>10);b[n++]=(uint8_t)hi;b[n++]=(uint8_t)(hi>>8);c=0xdc00+((c-65536)&1023);}
        b[n++]=(uint8_t)c;b[n++]=(uint8_t)(c>>8);
    }
    *used=n+4;
    *ref=(struct mp_reference){.version=1,.size=sizeof(*ref),.kind=s->kind,.scale=s->scale,.in=s->in,.out=s->out};
    strcpy(ref->path,path);return 0;
}
