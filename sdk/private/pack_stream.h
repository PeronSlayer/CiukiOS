/* Authored bounded ordinary/SZDD source stream. No upstream implementation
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
typedef int (*ciuki_pack_read)(void *,uint32_t,void *,uint32_t);
typedef int (*ciuki_pack_write)(void *,const void *,uint32_t);
/* Caller allocates this workspace off the kernel/native application's stack. */
struct ciuki_pack_stream {
    uint8_t window[4096],input[1024],output[1024];
    uint32_t source_bytes,bytes,at,cached,available,window_at,used,produced;
    int compressed;
    ciuki_pack_read read;
    void *reader;
};
static inline int ciuki_pack_stream_init(struct ciuki_pack_stream *s,uint32_t bytes,ciuki_pack_read read,void *ctx)
{
    if(!s || !read || !bytes || bytes>CIUKI_PACK_FILE_LIMIT) return -1;
    memset(s,0,sizeof(*s));s->source_bytes=bytes;s->bytes=bytes;s->read=read;s->reader=ctx;
    uint8_t header[14];uint32_t n=bytes<sizeof(header)?bytes:(uint32_t)sizeof(header);
    if(read(ctx,0,header,n)) return -1;
    if(n<4 || memcmp(header,"SZDD",4)) return 0;
    static const uint8_t signature[8]={'S','Z','D','D',0x88,0xf0,0x27,0x33};
    if(n!=sizeof(header) || memcmp(header,signature,8) || header[8]!='A') return -1;
    s->bytes=(uint32_t)header[10]|((uint32_t)header[11]<<8)|((uint32_t)header[12]<<16)|((uint32_t)header[13]<<24);
    if(!s->bytes || s->bytes>CIUKI_PACK_FILE_LIMIT) return -1;
    s->compressed=1;s->at=14;s->window_at=4080;memset(s->window,' ',sizeof(s->window));return 0;
}
static inline int ciuki_pack_byte(struct ciuki_pack_stream *s,uint8_t *out)
{
    if(s->at>=s->source_bytes) return -1;
    if(!s->available || s->at<s->cached || s->at-s->cached>=s->available) {
        s->cached=s->at;s->available=s->source_bytes-s->at;
        if(s->available>sizeof(s->input)) s->available=sizeof(s->input);
        if(s->read(s->reader,s->at,s->input,s->available)) return -1;
    }
    *out=s->input[s->at++-s->cached];return 0;
}
static inline int ciuki_pack_emit(struct ciuki_pack_stream *s,uint8_t byte,ciuki_pack_write write,void *ctx)
{
    if(s->produced>=s->bytes) return -1;
    s->window[s->window_at]=byte;s->window_at=(s->window_at+1)&4095;
    s->output[s->used++]=byte;s->produced++;
    if(s->used==sizeof(s->output)) { if(write(ctx,s->output,s->used)) return -1;s->used=0; }
    return 0;
}
static inline int ciuki_pack_stream_copy(struct ciuki_pack_stream *s,ciuki_pack_write write,void *ctx)
{
    if(!s || !write || !s->read || s->produced || !s->bytes) return -1;
    if(!s->compressed) {
        for(uint32_t at=0;at<s->bytes;) {
            uint32_t n=s->bytes-at;if(n>sizeof(s->input)) n=sizeof(s->input);
            if(s->read(s->reader,at,s->input,n) || write(ctx,s->input,n)) return -1;
            at+=n;
        }
        s->produced=s->bytes;return 0;
    }
    while(s->produced<s->bytes) {
        uint8_t flags;if(ciuki_pack_byte(s,&flags)) return -1;
        for(unsigned bit=0;bit<8 && s->produced<s->bytes;bit++) {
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
#endif
