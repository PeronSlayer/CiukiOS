/* Authored compressed bytes and callbacks; no vendor input.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "sdk/private/pack_stream.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
static uint8_t input[12000],output[10000];static uint32_t source_bytes,written;
static unsigned reads,writes,fail_read,fail_write;
static int source(void *ctx,uint32_t at,void *out,uint32_t bytes)
{
    (void)ctx;if(++reads==fail_read) return -1;
    assert(at<=source_bytes && bytes<=source_bytes-at);memcpy(out,input+at,bytes);return 0;
}
static int sink(void *ctx,const void *data,uint32_t bytes)
{
    (void)ctx;if(++writes==fail_write) return -1;
    assert(written+bytes<=sizeof(output));memcpy(output+written,data,bytes);written+=bytes;return 0;
}
static void header(uint32_t bytes)
{
    static const uint8_t h[14]={'S','Z','D','D',0x88,0xf0,0x27,0x33,'A','s'};
    memcpy(input,h,14);for(unsigned i=0;i<4;i++) input[10+i]=(uint8_t)(bytes>>(8*i));source_bytes=14;
}
static int decode(struct ciuki_pack_stream *s)
{
    reads=writes=written=0;
    return ciuki_pack_stream_init(s,source_bytes,source,NULL) || ciuki_pack_stream_copy(s,sink,NULL);
}
int main(void)
{
    struct ciuki_pack_stream *s=malloc(sizeof(*s));assert(s);
    header(18);input[source_bytes++]=0;input[source_bytes++]=0;input[source_bytes++]=15;
    assert(!decode(s) && written==18);for(unsigned i=0;i<written;i++) assert(output[i]==' ');
    header(19);input[source_bytes++]=1;input[source_bytes++]='A';input[source_bytes++]=0xf0;input[source_bytes++]=0xff;
    assert(!decode(s) && written==19);for(unsigned i=0;i<written;i++) assert(output[i]=='A');
    header(34);
    for(unsigned group=0;group<2;group++) { input[source_bytes++]=255;for(unsigned i=0;i<8;i++) input[source_bytes++]=(uint8_t)('A'+group*8+i); }
    input[source_bytes++]=0;input[source_bytes++]=255;input[source_bytes++]=255;
    assert(!decode(s) && written==34);assert(!memcmp(output,"ABCDEFGHIJKLMNOP",16));
    for(unsigned i=16;i<34;i++) assert(output[i]=='P');
    /* Literal groups cross both input/output chunk boundaries and wrap the
     * complete dictionary. Exact input consumption is independently checked. */
    header(8193);
    for(unsigned i=0;i<8193;) { input[source_bytes++]=255;for(unsigned j=0;j<8 && i<8193;j++,i++) input[source_bytes++]=(uint8_t)(i*37u); }
    uint32_t valid=source_bytes;assert(!decode(s) && written==8193);
    for(unsigned i=0;i<written;i++) assert(output[i]==(uint8_t)(i*37u));
    unsigned total_reads=reads,total_writes=writes;
    for(unsigned i=1;i<=total_reads;i++) { fail_read=i;assert(decode(s)); }fail_read=0;
    for(unsigned i=1;i<=total_writes;i++) { fail_write=i;assert(decode(s)); }fail_write=0;
    for(uint32_t cut=4;cut<valid;cut++) { source_bytes=cut;assert(decode(s)); }source_bytes=valid;
    input[source_bytes++]=0;assert(decode(s));source_bytes=valid;
    input[8]='B';assert(decode(s));input[8]='A';
    input[4]^=1;assert(decode(s));input[4]^=1;
    header(0);assert(decode(s));header(CIUKI_PACK_FILE_LIMIT+1);assert(decode(s));
    header(2);input[source_bytes++]=0;input[source_bytes++]=0;input[source_bytes++]=0;assert(decode(s));
    source_bytes=0;assert(decode(s));
    for(unsigned n=1;n<=1025;n++) {
        source_bytes=n;memset(input,'x',n);assert(!decode(s) && written==n && !memcmp(input,output,n));
    }
    assert(ciuki_pack_stream_init(s,CIUKI_PACK_FILE_LIMIT+1,source,NULL));
    free(s);puts("PASS package streams: raw, SZDD literal/space/overlap/wrap, 8193-byte chunks, every truncation/read/write failure, exact extents, modes and bounds");
}
