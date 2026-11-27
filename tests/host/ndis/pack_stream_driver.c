/* Byte-stream fixture entry for independently generated source media.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "sdk/private/pack_stream.h"
#include <stdio.h>
#include <stdlib.h>
struct input { const uint8_t *data;uint32_t bytes; };
static int source(void *ctx,uint32_t at,void *out,uint32_t bytes)
{
    const struct input *in=ctx;
    if(at>in->bytes || bytes>in->bytes-at) return -1;
    memcpy(out,in->data+at,bytes);return 0;
}
static int sink(void *ctx,const void *data,uint32_t bytes)
{ return fwrite(data,1,bytes,ctx)==bytes?0:-1; }
int main(int argc,char **argv)
{
    if(argc!=2) return 2;
    FILE *f=fopen(argv[1],"rb");if(!f) return 2;
    int result=1;uint8_t *data=NULL;struct ciuki_pack_stream *s=NULL;
    if(fseek(f,0,SEEK_END)) goto done;
    long size=ftell(f);if(size<=0 || size>CIUKI_PACK_FILE_LIMIT || fseek(f,0,SEEK_SET)) goto done;
    data=malloc((size_t)size);s=malloc(sizeof(*s));if(!data || !s || fread(data,1,(size_t)size,f)!=(size_t)size) goto done;
    struct input in={data,(uint32_t)size};
    result=ciuki_pack_stream_init(s,in.bytes,source,&in) || ciuki_pack_stream_copy(s,sink,stdout);
done:
    free(s);free(data);if(fclose(f)) result=1;return result;
}
