/* Byte-stream fixture entry for independently generated source media.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "sdk/private/pack_stream.h"
#include <stdio.h>
#include <stdlib.h>
struct input { const uint8_t *data;uint32_t bytes; };
static unsigned reads,writes,fail_read,fail_write;
static unsigned allocations,releases,fail_alloc;
static void *allocate(void *ctx,uint32_t bytes)
{ (void)ctx;return ++allocations==fail_alloc?NULL:malloc(bytes); }
static void release(void *ctx,void *memory,uint32_t bytes)
{ (void)ctx;(void)bytes;releases++;free(memory); }
static int source(void *ctx,uint32_t at,void *out,uint32_t bytes)
{
    const struct input *in=ctx;
    if(++reads==fail_read) return -1;
    if(at>in->bytes || bytes>in->bytes-at) return -1;
    memcpy(out,in->data+at,bytes);return 0;
}
static int sink(void *ctx,const void *data,uint32_t bytes)
{ if(++writes==fail_write) return -1;return fwrite(data,1,bytes,ctx)==bytes?0:-1; }
int main(int argc,char **argv)
{
    if(argc!=2 && argc!=3) return 2;
    const char *r=getenv("PACK_TEST_FAIL_READ"),*w=getenv("PACK_TEST_FAIL_WRITE");
    if(r) fail_read=(unsigned)strtoul(r,NULL,10);
    if(w) fail_write=(unsigned)strtoul(w,NULL,10);
    const char *a=getenv("PACK_TEST_FAIL_ALLOC");if(a) fail_alloc=(unsigned)strtoul(a,NULL,10);
    FILE *f=fopen(argv[1],"rb");if(!f) return 2;
    int result=1;uint8_t *data=NULL;struct ciuki_pack_stream *s=NULL;
    if(fseek(f,0,SEEK_END)) goto done;
    long size=ftell(f);if(size<=0 || size>CIUKI_PACK_FILE_LIMIT || fseek(f,0,SEEK_SET)) goto done;
    data=malloc((size_t)size);s=malloc(sizeof(*s));if(!data || !s || fread(data,1,(size_t)size,f)!=(size_t)size) goto done;
    struct input in={data,(uint32_t)size};
    result=(getenv("PACK_TEST_NO_ALLOC")?
        ciuki_pack_stream_init_named(s,in.bytes,source,&in,argc==3?argv[2]:NULL):
        ciuki_pack_stream_init_alloc(s,in.bytes,source,&in,argc==3?argv[2]:NULL,allocate,release,NULL)) || ciuki_pack_stream_copy(s,sink,stdout);
done:
    free(s);free(data);if(fclose(f)) result=1;
    if(releases!=allocations-(fail_alloc && fail_alloc<=allocations)) return 3;return result;
}
