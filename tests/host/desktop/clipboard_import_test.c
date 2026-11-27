/* SPDX-License-Identifier: MIT. Import preflight against the production store. */
#include "../../../apps/libdeskui/clipboard.h"
#include "../../../apps/libdeskui/clipfile.h"
#include "../../../apps/libdeskui/clipstore.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static struct clip_store store;
static size_t fail_size;
static unsigned failed;
void *__real_calloc(size_t,size_t);
void *__wrap_calloc(size_t n,size_t size)
{
    if(fail_size && n*size==fail_size){failed++;return NULL;}
    return __real_calloc(n,size);
}
static int transport(void *ctx,struct desk_clip_wire *w,const void *data,struct desk_clip_wire *r,void **out)
{return clip_request(ctx,1,w,data,r,out);}
static void put16(unsigned char *b,unsigned v){b[0]=v;b[1]=v>>8;}
static void record(unsigned char *b,unsigned i,unsigned format,unsigned size,unsigned offset)
{b+=4+89*i;put16(b,format);desk_put32(b+2,size);desk_put32(b+6,offset);}
int main(int argc,char **argv)
{
    assert(argc==2);const char *kind=argv[1];
    clip_init(&store);du_clip_bind(transport,&store);
    assert(!du_clip_open() && !du_clip_empty() && !du_clip_put(0x200,"keep",5) && !du_clip_close());
    unsigned sequence=store.sequence,owner=store.owner;
    unsigned count=1,total=18,bitmap=0,wmf=1,text=0,success=0;
    if(!strcmp(kind,"wmf-limit"))total=DESK_CLIP_ITEM_MAX;
    else if(!strcmp(kind,"wmf-alloc"))fail_size=30;
    else if(!strcmp(kind,"bitmap-alloc")){bitmap=1;wmf=0;total=28;fail_size=56;}
    else if(!strcmp(kind,"bitmap-total") || !strcmp(kind,"combined-total")){
        bitmap=1;wmf=!strcmp(kind,"combined-total");count=2;total=DESK_CLIP_BYTES_MAX;
    }else if(!strcmp(kind,"text-locale")){text=1;wmf=0;total=DESK_CLIP_BYTES_MAX;}
    else if(!strcmp(kind,"wmf-exact")){total=DESK_CLIP_ITEM_MAX-12;success=1;}
    else if(!strcmp(kind,"combined-exact")){bitmap=1;count=2;total=DESK_CLIP_BYTES_MAX-40;success=1;}
    else if(!strcmp(kind,"text-exact")){text=1;wmf=0;total=DESK_CLIP_BYTES_MAX-4;success=1;}
    else if(!strcmp(kind,"text-slots")){text=1;wmf=0;count=DESK_CLIP_FORMATS_MAX;total=count;}
    else if(!strcmp(kind,"bitmap-aliases")){bitmap=1;wmf=0;count=2;total=56;}
    else assert(!"unknown preflight case");
    unsigned start=4+89*count,bytes=start+total;
    /* Arm the failure only after the independently encoded file is ready. */
    size_t allocation=fail_size;fail_size=0;
    unsigned char *file=calloc(1,bytes);assert(file);put16(file,0xc350);put16(file+2,count);
    if(bitmap){
        record(file,0,2,28,start);unsigned char *b=file+start;
        desk_put32(b+4,2);desk_put32(b+8,2);desk_put32(b+12,2);put16(b+16,1);put16(b+18,1);b[24]=0x80;b[26]=0x40;
        if(count==2)record(file,1,wmf?3:0x200,total-28,start+28);
    }else record(file,0,text?1:3,total,start);
    if(!strcmp(kind,"text-slots")){
        for(unsigned i=0;i<count;i++)record(file,i,i?0x200+i:1,1,start+i);
    }
    if(!strcmp(kind,"bitmap-aliases")){
        record(file,1,0x82,28,start+28);memcpy(file+start+28,file+start,28);
    }
    if(wmf){unsigned char *b=file+start+(bitmap?28:0);put16(b,1);put16(b+2,9);}
    fail_size=allocation;
    int error=du_clip_import(file,bytes);fail_size=0;
    if(success){assert(!error && store.bytes==DESK_CLIP_BYTES_MAX && store.count==(text?2:count) && !store.opener);}
    else{
        assert(error<0);
        assert(store.sequence==sequence && store.owner==owner && store.count==1 && store.bytes==5);
        assert(store.items[0].format==0x200 && !memcmp(store.items[0].data,"keep",5) && !store.opener);
    }
    if(allocation)assert(failed==1 && error==-ENOMEM);
    free(file);du_clip_bind(NULL,NULL);clip_destroy(&store);
    printf("PASS import preflight %s: %s\n",success?"accepts exact limit":"preserves existing clipboard",kind);fflush(stdout);
    return 0;
}
