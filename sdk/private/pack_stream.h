/* Authored bounded ordinary/SZDD/KWAJ/CAB source stream. No upstream implementation
 * copied. Format/selection research: docs/design/ndis-driver-pack-install.md.
 * Private installer mechanism, not an SDK ABI. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_PRIVATE_PACK_STREAM_H
#define CIUKI_PRIVATE_PACK_STREAM_H
#include <stdint.h>
#include <stddef.h>
/* abi.h also defines __CIUKIOS__ inside the freestanding kernel. The
 * consumer's kernel declarations, rather than that ABI tag, identify it. */
#ifndef CIUKI_KERNEL_H
#include <string.h>
#endif
#define CIUKI_PACK_FILE_LIMIT (4u*1024u*1024u)
/* fx-ndis rounds 16/17 (lead decisions): no driver-package file has a size
 * limit (SetupAPI and SetupX copy files of any size); its stream is bounded
 * only by the 32-bit file size FAT32 allows. CIUKI_PACK_FILE_LIMIT stays the
 * default of ciuki_pack_stream_init_alloc for other callers. */
#define CIUKI_PACK_INF_LIMIT 0xffffffffu
typedef int (*ciuki_pack_read)(void *,uint32_t,void *,uint32_t);
typedef int (*ciuki_pack_write)(void *,const void *,uint32_t);
typedef void *(*ciuki_pack_alloc)(void *,uint32_t);
typedef void (*ciuki_pack_release)(void *,void *,uint32_t);
/* Caller allocates this workspace off the kernel/native application's stack. */
struct ciuki_pack_stream {
    uint8_t window[32768],input[1024],output[1024];
    uint32_t source_bytes,bytes,at,cached,available,window_at,used,produced;
    uint32_t end;
    unsigned bit_byte,bit_count;
    struct { uint16_t counts[16],symbols[288]; } trees[5];
    uint8_t lengths[320];
    struct { uint32_t at,end,bytes;uint16_t blocks,codec; } folders[32];
    uint32_t cab_folder,cab_skip,cab_bytes,cab_reserve;
    int compressed; /* 0 ordinary, 1 LZSS, 2 KWAJ stored, 3 XOR, 4 LZH, 5 MSZIP, 6 CAB */
    ciuki_pack_read read;
    void *reader;
    ciuki_pack_alloc alloc;
    ciuki_pack_release release;
    void *allocator;
    /* Largest source and decoded length this stream accepts (round 16). */
    uint32_t limit;
};
static inline int ciuki_pack_byte(struct ciuki_pack_stream *s,uint8_t *out)
{
    if(s->at>=s->end) return -1;
    if(!s->available || s->at<s->cached || s->at-s->cached>=s->available) {
        s->cached=s->at;s->available=s->end-s->at;
        if(s->available>sizeof(s->input)) s->available=sizeof(s->input);
        if(s->read(s->reader,s->at,s->input,s->available)) return -1;
    }
    *out=s->input[s->at++-s->cached];return 0;
}
static inline int ciuki_pack_emit(struct ciuki_pack_stream *s,uint8_t byte,ciuki_pack_write write,void *ctx)
{
    if(s->produced>=s->bytes) return -1;
    s->window[s->window_at]=byte;s->window_at=(s->window_at+1)&(s->compressed>=5?32767:4095);
    s->output[s->used++]=byte;s->produced++;
    if(s->used==sizeof(s->output)) { if(write(ctx,s->output,s->used)) return -1;s->used=0; }
    return 0;
}
#include "pack_huffman.h"
static inline int ciuki_pack_lzss(struct ciuki_pack_stream *s,ciuki_pack_write write,void *ctx,int sized)
{
    while(sized?s->produced<s->bytes:s->at<s->source_bytes) {
        uint8_t flags;if(ciuki_pack_byte(s,&flags)) return -1;
        /* EOF may finish a partial group, but not a flag with no token. */
        if(s->at==s->source_bytes) return -1;
        for(unsigned bit=0;bit<8 && (sized?s->produced<s->bytes:s->at<s->source_bytes);bit++) {
            uint8_t a;if(ciuki_pack_byte(s,&a)) return -1;
            if(flags&(1u<<bit)) { if(ciuki_pack_emit(s,a,write,ctx)) return -1; }
            else {
                uint8_t b;if(ciuki_pack_byte(s,&b)) return -1;
                unsigned offset=(unsigned)a|((unsigned)(b&0xf0)<<4),count=(b&15u)+3u;
                if(count>s->bytes-s->produced) return -1;
                for(unsigned i=0;i<count;i++) if(ciuki_pack_emit(s,s->window[(offset+i)&4095],write,ctx)) return -1;
            }
        }
    }
    if(s->at!=s->source_bytes) return -1;
    if(s->used && write(ctx,s->output,s->used)) return -1;
    s->used=0;return 0;
}
static inline uint32_t ciuki_pack_u16(const uint8_t *p)
{ return (uint32_t)p[0]|((uint32_t)p[1]<<8); }
static inline uint32_t ciuki_pack_u32(const uint8_t *p)
{ return ciuki_pack_u16(p)|(ciuki_pack_u16(p+2)<<16); }
/* Header metadata is bounded by the payload offset, never interpreted as a
 * source/destination path. A NULL output skips an uninterpreted extent. */
static inline int ciuki_pack_header(struct ciuki_pack_stream *s,uint32_t *at,uint32_t end,void *out,uint32_t bytes)
{
    if(*at>end || bytes>end-*at || (out && s->read(s->reader,*at,out,bytes))) return -1;
    *at+=bytes;return 0;
}
static inline int ciuki_pack_count(void *ctx,const void *data,uint32_t bytes)
{ (void)ctx;(void)data;(void)bytes;return 0; }
#include "pack_cab.h"
/* limit: CIUKI_PACK_FILE_LIMIT, or CIUKI_PACK_INF_LIMIT for a driver-package file. */
static inline int ciuki_pack_stream_init_limit(struct ciuki_pack_stream *s,uint32_t bytes,ciuki_pack_read read,void *ctx,
                                              const char *member,ciuki_pack_alloc alloc,ciuki_pack_release release,void *allocator,
                                              uint32_t limit)
{
    if(!s || !read || !bytes || !limit || bytes>limit || !!alloc!=!!release) return -1;
    memset(s,0,sizeof(*s));s->source_bytes=s->end=bytes;s->bytes=bytes;s->read=read;s->reader=ctx;s->limit=limit;
    s->alloc=alloc;s->release=release;s->allocator=allocator;
    uint8_t header[14];uint32_t n=bytes<sizeof(header)?bytes:(uint32_t)sizeof(header);
    if(read(ctx,0,header,n)) return -1;
    if(n>=4 && !memcmp(header,"MSCF",4)) return ciuki_pack_cab_init(s,member);
    if(member) return -1;
    int szdd=n>=4 && !memcmp(header,"SZDD",4),kwaj=n>=4 && !memcmp(header,"KWAJ",4);
    if(!szdd && !kwaj) return 0;
    static const uint8_t szdd_sig[8]={'S','Z','D','D',0x88,0xf0,0x27,0x33};
    static const uint8_t kwaj_sig[8]={'K','W','A','J',0x88,0xf0,0x27,0xd1};
    if(n!=sizeof(header) || memcmp(header,szdd?szdd_sig:kwaj_sig,8)) return -1;
    s->compressed=1;s->window_at=szdd?4080:4078;
    memset(s->window,' ',sizeof(s->window));
    if(szdd) {
        if(header[8]!='A') return -1;
        s->at=14;s->bytes=ciuki_pack_u32(header+10);
    } else {
        uint32_t method=ciuki_pack_u16(header+8),offset=ciuki_pack_u16(header+10);
        uint32_t flags=ciuki_pack_u16(header+12),at=14;
        if(method>4 || (flags&~63u) || offset<at || offset>=bytes) return -1;
        uint8_t value[4];s->bytes=0;
        if(flags&1) {
            if(ciuki_pack_header(s,&at,offset,value,4)) return -1;
            s->bytes=ciuki_pack_u32(value);
            if(!s->bytes || s->bytes>s->limit) return -1;
        }
        if((flags&2) && ciuki_pack_header(s,&at,offset,NULL,2)) return -1;
        if(flags&4) {
            if(ciuki_pack_header(s,&at,offset,value,2) ||
               ciuki_pack_header(s,&at,offset,NULL,ciuki_pack_u16(value))) return -1;
        }
        for(unsigned flag=8;flag<=16;flag<<=1) if(flags&flag) {
            unsigned limit=flag==8?9:4,i=0;
            for(;i<limit;i++) {
                if(ciuki_pack_header(s,&at,offset,value,1)) return -1;
                if(!value[0]) break;
            }
            if(i==limit) return -1;
        }
        if(flags&32) {
            if(ciuki_pack_header(s,&at,offset,value,2) ||
               ciuki_pack_header(s,&at,offset,NULL,ciuki_pack_u16(value))) return -1;
        }
        s->at=offset;
        if(method<2) {
            if((flags&1) && s->bytes!=bytes-offset) return -1;
            s->bytes=bytes-offset;s->compressed=method?3:2;
        } else if(method>=3) {
            uint32_t declared=s->bytes;
            s->compressed=method==3?4:5;s->window_at=0;
            s->bytes=declared?declared:s->limit;
            if(ciuki_pack_huffman(s,ciuki_pack_count,NULL) || !s->produced ||
               (declared && s->produced!=declared)) return -1;
            s->bytes=s->produced;s->at=offset;s->end=bytes;
            s->produced=s->used=s->available=s->cached=s->bit_byte=s->bit_count=0;
            s->window_at=0;memset(s->window,' ',sizeof(s->window));
        } else if(!(flags&1)) {
            /* Count a lengthless LZSS stream before the caller allocates a
             * destination. Both passes retain the same bounded workspace. */
            s->bytes=s->limit;
            if(ciuki_pack_lzss(s,ciuki_pack_count,NULL,0)) return -1;
            s->bytes=s->produced;s->at=offset;s->produced=s->used=s->available=s->cached=0;
            s->window_at=4078;memset(s->window,' ',sizeof(s->window));
        }
    }
    return !s->bytes || s->bytes>s->limit?-1:0;
}
static inline int ciuki_pack_stream_init_alloc(struct ciuki_pack_stream *s,uint32_t bytes,ciuki_pack_read read,void *ctx,
                                              const char *member,ciuki_pack_alloc alloc,ciuki_pack_release release,void *allocator)
{ return ciuki_pack_stream_init_limit(s,bytes,read,ctx,member,alloc,release,allocator,CIUKI_PACK_FILE_LIMIT); }
static inline int ciuki_pack_stream_init_named(struct ciuki_pack_stream *s,uint32_t bytes,ciuki_pack_read read,void *ctx,const char *member)
{ return ciuki_pack_stream_init_alloc(s,bytes,read,ctx,member,NULL,NULL,NULL); }
static inline int ciuki_pack_stream_init(struct ciuki_pack_stream *s,uint32_t bytes,ciuki_pack_read read,void *ctx)
{ return ciuki_pack_stream_init_named(s,bytes,read,ctx,NULL); }
static inline int ciuki_pack_stream_copy(struct ciuki_pack_stream *s,ciuki_pack_write write,void *ctx)
{
    if(!s || !write || !s->read || s->produced || !s->bytes) return -1;
    if(s->compressed==6) return ciuki_pack_cab_copy(s,write,ctx);
    if(s->compressed==1) return ciuki_pack_lzss(s,write,ctx,1);
    if(s->compressed>=4) return ciuki_pack_huffman(s,write,ctx) || s->produced!=s->bytes?-1:0;
    if(s->at>s->source_bytes || s->bytes!=s->source_bytes-s->at) return -1;
    while(s->produced<s->bytes) {
        uint32_t n=s->bytes-s->produced;if(n>sizeof(s->input)) n=sizeof(s->input);
        if(s->read(s->reader,s->at,s->input,n)) return -1;
        if(s->compressed==3) for(uint32_t i=0;i<n;i++) s->input[i]^=255;
        if(write(ctx,s->input,n)) return -1;
        s->at+=n;s->produced+=n;
    }
    return 0;
}
#endif
