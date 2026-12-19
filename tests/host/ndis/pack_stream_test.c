/* Authored compressed bytes and callbacks; no vendor input.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "sdk/private/pack_stream.h"
#include "pack_media.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
static uint8_t input[600000],output[10000];static uint32_t source_bytes,written;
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
static void kwaj_header(unsigned method,unsigned flags,uint32_t bytes)
{
    const uint8_t h[14]={'K','W','A','J',0x88,0xf0,0x27,0xd1};memcpy(input,h,14);
    input[8]=(uint8_t)method;input[9]=(uint8_t)(method>>8);input[12]=(uint8_t)flags;input[13]=(uint8_t)(flags>>8);
    source_bytes=14;
    if(flags&1) for(unsigned i=0;i<4;i++) input[source_bytes++]=(uint8_t)(bytes>>(8*i));
    if(flags&2) { input[source_bytes++]=0xab;input[source_bytes++]=0xcd; }
    if(flags&4) { input[source_bytes++]=3;input[source_bytes++]=0;memcpy(input+source_bytes,"abc",3);source_bytes+=3; }
    if(flags&8) { memcpy(input+source_bytes,"..\\evil!",9);source_bytes+=9; }
    if(flags&16) { memcpy(input+source_bytes,"sys",4);source_bytes+=4; }
    if(flags&32) { input[source_bytes++]=4;input[source_bytes++]=0;memcpy(input+source_bytes,"x\0y\0",4);source_bytes+=4; }
    /* Absolute payload offset can include uninterpreted header padding. */
    memset(input+source_bytes,0x55,3);source_bytes+=3;
    input[10]=(uint8_t)source_bytes;input[11]=(uint8_t)(source_bytes>>8);
}
static void kwaj_literals(unsigned method,unsigned flags,uint32_t bytes)
{
    kwaj_header(method,flags,bytes);
    if(method>=3) {
        uint8_t *plain=malloc(bytes);assert(plain);
        for(uint32_t i=0;i<bytes;i++) plain[i]=(uint8_t)(i*37u);
        size_t n=pack_media_body(input+source_bytes,sizeof(input)-source_bytes,plain,bytes,method);
        assert(n);source_bytes+=(uint32_t)n;free(plain);return;
    }
    for(uint32_t i=0;i<bytes;) {
        if(method==2) input[source_bytes++]=255;
        unsigned group=method==2?8:1;
        for(unsigned j=0;j<group && i<bytes;j++,i++) input[source_bytes++]=(uint8_t)(i*37u)^(method==1?255:0);
    }
}
static int space_sink(void *ctx,const void *data,uint32_t bytes)
{
    (void)ctx;const uint8_t *p=data;for(uint32_t i=0;i<bytes;i++) assert(p[i]==' ');
    written+=bytes;return 0;
}
static int count_sink(void *ctx,const void *data,uint32_t bytes)
{ (void)ctx;(void)data;written+=bytes;return 0; }
static void kwaj_tests(struct ciuki_pack_stream *s)
{
    /* All combinations of optional header records, including absent length.
     * Embedded names/text supply no path authority. */
    for(unsigned method=0;method<=4;method++) for(unsigned flags=0;flags<64;flags++) {
        kwaj_literals(method,flags,8193);assert(!decode(s) && written==8193 && s->bytes==8193);
        for(unsigned i=0;i<written;i++) assert(output[i]==(uint8_t)(i*37u));
        assert(ciuki_pack_stream_copy(s,sink,NULL)); /* one-shot copy */
    }
    for(unsigned method=0;method<=4;method++) {
        kwaj_literals(method,63,1057);assert(!decode(s));
        unsigned nr=reads,nw=writes;uint32_t valid=source_bytes;
        for(unsigned i=1;i<=nr;i++) { fail_read=i;assert(decode(s)); }fail_read=0;
        for(unsigned i=1;i<=nw;i++) { fail_write=i;assert(decode(s)); }fail_write=0;
        for(uint32_t cut=4;cut<valid;cut++) { source_bytes=cut;assert(decode(s)); }source_bytes=valid;
        input[source_bytes++]=0;assert(decode(s));
        kwaj_literals(method,0,1057);assert(!decode(s));nr=reads;
        for(unsigned i=1;i<=nr;i++) { fail_read=i;assert(decode(s)); }fail_read=0;
    }
    /* The different initial position is visible through an overlapping
     * backreference. A copied SZDD dictionary policy produces other bytes. */
    for(unsigned flags=0;flags<=1;flags++) {
        kwaj_header(2,flags,19);input[source_bytes++]=1;input[source_bytes++]='A';
        input[source_bytes++]=0xee;input[source_bytes++]=0xff;
        assert(!decode(s) && written==19);for(unsigned i=0;i<written;i++) assert(output[i]=='A');
        kwaj_header(2,flags,18);input[source_bytes++]=0;input[source_bytes++]=0;input[source_bytes++]=15;
        assert(!decode(s) && written==18);for(unsigned i=0;i<written;i++) assert(output[i]==' ');
    }
    const unsigned invalid_methods[]={5,6,65535};
    for(unsigned i=0;i<sizeof(invalid_methods)/sizeof(invalid_methods[0]);i++) {
        kwaj_literals(0,1,1);input[8]=(uint8_t)invalid_methods[i];input[9]=(uint8_t)(invalid_methods[i]>>8);assert(decode(s));
    }
    for(unsigned bit=6;bit<16;bit++) { kwaj_literals(0,1,1);input[12+bit/8]|=(uint8_t)(1u<<(bit%8));assert(decode(s)); }
    for(unsigned i=4;i<8;i++) { kwaj_literals(0,1,1);input[i]^=1;assert(decode(s)); }
    for(unsigned offset=0;offset<=20;offset++) {
        kwaj_literals(0,1,1);input[10]=(uint8_t)offset;input[11]=0;assert(decode(s));
    }
    kwaj_literals(0,1,1);input[10]=input[11]=255;assert(decode(s));
    kwaj_literals(0,8,1);memset(input+14,'x',9);assert(decode(s));
    kwaj_literals(0,16,1);memset(input+14,'x',4);assert(decode(s));
    kwaj_literals(0,4,1);input[14]=input[15]=255;assert(decode(s));
    kwaj_literals(0,32,1);input[14]=input[15]=255;assert(decode(s));
    for(unsigned method=0;method<=4;method++) {
        kwaj_header(method,1,0);input[source_bytes++]=0;assert(decode(s));
        kwaj_header(method,1,CIUKI_PACK_FILE_LIMIT+1);input[source_bytes++]=0;assert(decode(s));
        kwaj_header(method,0,0);assert(decode(s));
    }
    kwaj_header(2,0,0);input[source_bytes++]=255;assert(decode(s)); /* flag only */
    kwaj_header(2,0,0);input[source_bytes++]=0;input[source_bytes++]=0;assert(decode(s)); /* short match */
    kwaj_header(2,1,2);input[source_bytes++]=0;input[source_bytes++]=0;input[source_bytes++]=0;assert(decode(s)); /* output overrun */
    /* Exact 4 MiB output without a declared length, then one byte too many.
     * Use matches from the initial space-filled dictionary and a counting sink. */
    kwaj_header(2,0,0);
    for(uint32_t i=0;i<CIUKI_PACK_FILE_LIMIT;) {
        input[source_bytes++]=0;
        for(unsigned j=0;j<8 && i<CIUKI_PACK_FILE_LIMIT;j++) {
            uint32_t left=CIUKI_PACK_FILE_LIMIT-i,n=left<18?left:18;
            assert(n>=3);input[source_bytes++]=0;input[source_bytes++]=(uint8_t)(n-3);i+=n;
        }
    }
    reads=writes=written=0;assert(!ciuki_pack_stream_init(s,source_bytes,source,NULL) && s->bytes==CIUKI_PACK_FILE_LIMIT);
    assert(!ciuki_pack_stream_copy(s,space_sink,NULL) && written==CIUKI_PACK_FILE_LIMIT);
    /* Final group has one token; set its next flag bit for an extra literal. */
    input[source_bytes-3]=2;input[source_bytes++]='x';assert(decode(s));
    /* fx-ndis round 16: an INF stream has no 4 MiB bound; the same
     * lengthless stream decodes its 4 MiB + 1 bytes under CIUKI_PACK_INF_LIMIT. */
    reads=writes=written=0;
    assert(!ciuki_pack_stream_init_limit(s,source_bytes,source,NULL,NULL,NULL,NULL,NULL,CIUKI_PACK_INF_LIMIT) &&
           s->bytes==CIUKI_PACK_FILE_LIMIT+1u && s->limit==CIUKI_PACK_INF_LIMIT);
    assert(!ciuki_pack_stream_copy(s,count_sink,NULL) && written==CIUKI_PACK_FILE_LIMIT+1u);
    assert(ciuki_pack_stream_init_limit(s,source_bytes,source,NULL,NULL,NULL,NULL,NULL,CIUKI_PACK_FILE_LIMIT));
    assert(ciuki_pack_stream_init_limit(s,source_bytes,source,NULL,NULL,NULL,NULL,NULL,0));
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
    /* A declared SZDD length past 4 MiB: refused for package files, accepted
     * for an INF (round 16, lead decision 2). */
    header(CIUKI_PACK_FILE_LIMIT+1);input[source_bytes++]=0;
    assert(ciuki_pack_stream_init(s,source_bytes,source,NULL));
    assert(!ciuki_pack_stream_init_limit(s,source_bytes,source,NULL,NULL,NULL,NULL,NULL,CIUKI_PACK_INF_LIMIT) &&
           s->bytes==CIUKI_PACK_FILE_LIMIT+1u);
    kwaj_tests(s);
    free(s);puts("PASS package streams: raw/SZDD/all five KWAJ methods, 320 optional-header combinations, lengthless counting, overlap/wrap/chunks, read/write/truncation failures, exact 4 MiB and overflow refusal, INF streams past 4 MiB");
}
