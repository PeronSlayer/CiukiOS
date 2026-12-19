/* Authored standard CAB LZX decoder. SPDX-License-Identifier: GPL-2.0-only
 * Algorithm sources and deliberate framing bounds: ndis-driver-pack-install.md.
 * Included after the CAB reader/output primitives. No upstream source copied. */
#ifndef CIUKI_PRIVATE_PACK_LZX_H
#define CIUKI_PRIVATE_PACK_LZX_H
struct ciuki_pack_lzx_tree {
    uint16_t count[17],symbol[656];
};
struct ciuki_pack_lzx {
    struct ciuki_pack_lzx_tree main,length,aligned,pre;
    uint8_t main_len[656],length_len[249],aligned_len[8],pre_len[20];
    uint32_t repeat[3],left,block_length,type,word,bits,intel,position,slots;
    uint8_t frame[32768];
    uint8_t window[];
};
/* A minimal, non-prefetching word reader makes the compressed frame boundary
 * explicit. Bits are MSB-first within little-endian 16-bit words. */
static inline int ciuki_pack_lzx_bits(struct ciuki_pack_stream *s,struct ciuki_pack_lzx *l,unsigned n,uint32_t *value)
{
    uint32_t result=0;
    while(n--) {
        if(!l->bits) {
            uint8_t lo,hi;if(ciuki_pack_byte(s,&lo) || ciuki_pack_byte(s,&hi)) return -1;
            l->word=(uint32_t)lo|((uint32_t)hi<<8);l->bits=16;
        }
        result=(result<<1)|((l->word>>--l->bits)&1u);
    }
    *value=result;return 0;
}
static inline int ciuki_pack_lzx_tree(struct ciuki_pack_lzx_tree *t,const uint8_t *lengths,unsigned n,int empty)
{
    memset(t,0,sizeof(*t));
    for(unsigned i=0;i<n;i++) { if(lengths[i]>16) return -1;t->count[lengths[i]]++; }
    if(t->count[0]==n) return empty?0:-1;
    unsigned space=1,at=0;
    for(unsigned bits=1;bits<=16;bits++) {
        space*=2;if(t->count[bits]>space) return -1;space-=t->count[bits];
        for(unsigned i=0;i<n;i++) if(lengths[i]==bits) t->symbol[at++]=(uint16_t)i;
    }
    /* LZX requires a complete code, except an unused all-zero length tree. */
    return space?-1:0;
}
static inline int ciuki_pack_lzx_symbol(struct ciuki_pack_stream *s,struct ciuki_pack_lzx *l,
                                       const struct ciuki_pack_lzx_tree *t,uint32_t *value)
{
    uint32_t code=0,first=0,index=0;
    for(unsigned bits=1;bits<=16;bits++) {
        uint32_t bit;if(ciuki_pack_lzx_bits(s,l,1,&bit)) return -1;
        code=(code<<1)|bit;
        if(code>=first && code-first<t->count[bits]) { *value=t->symbol[index+code-first];return 0; }
        index+=t->count[bits];first=(first+t->count[bits])<<1;
    }
    return -1;
}
static inline int ciuki_pack_lzx_lengths(struct ciuki_pack_stream *s,struct ciuki_pack_lzx *l,
                                        uint8_t *lengths,unsigned begin,unsigned end)
{
    for(unsigned i=0;i<20;i++) {
        uint32_t n;if(ciuki_pack_lzx_bits(s,l,4,&n)) return -1;l->pre_len[i]=(uint8_t)n;
    }
    if(ciuki_pack_lzx_tree(&l->pre,l->pre_len,20,0)) return -1;
    while(begin<end) {
        uint32_t symbol,n=1,value;
        if(ciuki_pack_lzx_symbol(s,l,&l->pre,&symbol)) return -1;
        if(symbol==17 || symbol==18) {
            if(ciuki_pack_lzx_bits(s,l,symbol==17?4:5,&n)) return -1;
            n+=symbol==17?4:20;value=0;
        } else {
            if(symbol==19) {
                if(ciuki_pack_lzx_bits(s,l,1,&n) || ciuki_pack_lzx_symbol(s,l,&l->pre,&symbol) || symbol>16) return -1;
                n+=4;
            }
            value=(lengths[begin]+17u-symbol)%17u;
        }
        if(n>end-begin) return -1;
        while(n--) lengths[begin++]=(uint8_t)value;
    }
    return 0;
}
static inline unsigned ciuki_pack_lzx_extra(unsigned slot)
{ return slot<4?0:slot>=36?17:slot/2-1; }
static inline int ciuki_pack_lzx_block(struct ciuki_pack_stream *s,struct ciuki_pack_lzx *l,uint32_t remaining)
{
    if(l->type==3 && (l->block_length&1)) { uint8_t pad;if(ciuki_pack_byte(s,&pad)) return -1; }
    uint32_t high,low;
    if(ciuki_pack_lzx_bits(s,l,3,&l->type) || ciuki_pack_lzx_bits(s,l,16,&high) || ciuki_pack_lzx_bits(s,l,8,&low)) return -1;
    l->left=l->block_length=(high<<8)|low;
    if(!l->left || l->left>remaining) return -1;
    if(l->type==3) {
        /* Raw blocks discard 1..16 alignment bits, even at a word boundary. */
        if(!l->bits && ciuki_pack_lzx_bits(s,l,16,&low)) return -1;l->bits=0;
        for(unsigned i=0;i<3;i++) {
            uint8_t data[4];for(unsigned j=0;j<4;j++) if(ciuki_pack_byte(s,data+j)) return -1;
            l->repeat[i]=ciuki_pack_u32(data);
        }
        return 0;
    }
    if(l->type!=1 && l->type!=2) return -1;
    if(l->type==2) {
        for(unsigned i=0;i<8;i++) { if(ciuki_pack_lzx_bits(s,l,3,&low)) return -1;l->aligned_len[i]=(uint8_t)low; }
        if(ciuki_pack_lzx_tree(&l->aligned,l->aligned_len,8,0)) return -1;
    }
    if(ciuki_pack_lzx_lengths(s,l,l->main_len,0,256) || ciuki_pack_lzx_lengths(s,l,l->main_len,256,256+l->slots*8) ||
       ciuki_pack_lzx_tree(&l->main,l->main_len,256+l->slots*8,0) ||
       ciuki_pack_lzx_lengths(s,l,l->length_len,0,249) || ciuki_pack_lzx_tree(&l->length,l->length_len,249,1)) return -1;
    return 0;
}
static inline void ciuki_pack_lzx_translate(struct ciuki_pack_lzx *l,uint32_t at,unsigned bytes)
{
    /* Translation changes output, never the history used by subsequent matches.
     * int64 arithmetic preserves the signed 32-bit rules without C overflow. */
    if(!l->intel || bytes<=10 || at/32768>=32768) return;
    int64_t filesize=l->intel<=INT32_MAX?(int64_t)l->intel:(int64_t)l->intel-0x100000000ll;
    for(unsigned i=0;i<bytes-10;) {
        if(l->frame[i++]!=0xe8) continue;
        uint32_t raw=ciuki_pack_u32(l->frame+i);
        int64_t absolute=raw<=INT32_MAX?(int64_t)raw:(int64_t)raw-0x100000000ll,pos=(int64_t)at+i-1;
        if(absolute>=-pos && absolute<filesize) {
            uint32_t relative=(uint32_t)(absolute>=0?absolute-pos:absolute+filesize);
            for(unsigned j=0;j<4;j++) l->frame[i+j]=(uint8_t)(relative>>(8*j));
        }
        i+=4;
    }
}
static inline int ciuki_pack_lzx_frame(struct ciuki_pack_stream *s,struct ciuki_pack_lzx *l,unsigned bytes,uint32_t window)
{
    unsigned written=0;uint32_t mask=window-1;
    while(written<bytes) {
        if(!l->left && ciuki_pack_lzx_block(s,l,s->bytes-s->produced-written)) return -1;
        uint32_t n=1,offset=0,symbol;
        if(l->type==3) { uint8_t value;if(ciuki_pack_byte(s,&value)) return -1;symbol=value; }
        else if(ciuki_pack_lzx_symbol(s,l,&l->main,&symbol)) return -1;
        if(l->type!=3 && symbol>=256) {
            symbol-=256;n=(symbol&7)+2;
            if((symbol&7)==7) { uint32_t extra;if(ciuki_pack_lzx_symbol(s,l,&l->length,&extra)) return -1;n+=extra; }
            unsigned slot=symbol>>3;
            if(slot<3) {
                offset=l->repeat[slot];
                if(slot) { l->repeat[slot]=l->repeat[0];l->repeat[0]=offset; }
            } else {
                unsigned extra=ciuki_pack_lzx_extra(slot);uint32_t base=0,value=0;
                for(unsigned i=0;i<slot;i++) base+=1u<<ciuki_pack_lzx_extra(i);
                offset=base-2;
                if(l->type==2 && extra>=3) {
                    if(ciuki_pack_lzx_bits(s,l,extra-3,&value)) return -1;offset+=value<<3;
                    if(ciuki_pack_lzx_symbol(s,l,&l->aligned,&value)) return -1;offset+=value;
                } else { if(ciuki_pack_lzx_bits(s,l,extra,&value)) return -1;offset+=value; }
                l->repeat[2]=l->repeat[1];l->repeat[1]=l->repeat[0];l->repeat[0]=offset;
            }
            if(!offset || offset>window || offset>s->produced+written) return -1;
        }
        if(n>bytes-written || n>l->left) return -1;l->left-=n;
        while(n--) {
            uint8_t value=offset?l->window[(l->position-offset)&mask]:(uint8_t)symbol;
            l->window[l->position++&mask]=value;l->frame[written++]=value;
        }
    }
    l->bits=0; /* every compressed frame is word aligned */
    ciuki_pack_lzx_translate(l,s->produced,bytes);return 0;
}
static inline int ciuki_pack_cab_lzx(struct ciuki_pack_stream *s,ciuki_pack_write write,void *ctx)
{
    unsigned f=s->cab_folder,window_bits=s->folders[f].codec>>8;
    if(window_bits<15 || window_bits>21) return -1;
    uint32_t window=1u<<window_bits,allocation=(uint32_t)sizeof(struct ciuki_pack_lzx)+window;
    if(!s->alloc || !s->release) return -1;
    struct ciuki_pack_lzx *l=s->alloc(s->allocator,allocation);if(!l) return -1;
    memset(l,0,sizeof(*l));l->repeat[0]=l->repeat[1]=l->repeat[2]=1;
    l->slots=window_bits==21?50:window_bits==20?42:window_bits*2;
    uint32_t at=s->folders[f].at,selected=s->bytes;
    struct ciuki_pack_cab_output out={write,ctx,0,s->cab_skip,selected,0};
    s->bytes=s->folders[f].bytes;s->produced=s->used=0;int result=-1;
    for(unsigned block=0;block<s->folders[f].blocks;block++) {
        uint8_t header[8];if(ciuki_pack_cab_read(s,at,header,8)) goto done;
        uint32_t size=ciuki_pack_u16(header+4),plain=ciuki_pack_u16(header+6),sum=0;
        at+=8+s->cab_reserve;
        if(!size || size>38912 || !plain || plain>32768 || at>s->source_bytes || size>s->source_bytes-at ||
           plain>s->bytes-s->produced || (block+1<s->folders[f].blocks && plain!=32768)) goto done;
        if(ciuki_pack_u32(header) && (ciuki_pack_cab_checksum(s,at,size,&sum) ||
           (sum^ciuki_pack_u32(header+4))!=ciuki_pack_u32(header))) goto done;
        s->at=at;s->end=at+size;s->available=0;
        if(!block) {
            uint32_t intel,high,low;
            if(ciuki_pack_lzx_bits(s,l,1,&intel)) goto done;
            if(intel) {
                if(ciuki_pack_lzx_bits(s,l,16,&high) || ciuki_pack_lzx_bits(s,l,16,&low)) goto done;
                l->intel=(high<<16)|low;
            }
        }
        if(ciuki_pack_lzx_frame(s,l,plain,window)) goto done;
        /* Raw-block padding may finish this CFDATA or start the next one.
         * Mark a consumed pad so the next block header does not read it twice.
         * Only a folder's final raw block may omit the pad entirely. */
        if(!l->left && l->type==3 && (l->block_length&1) && s->at+1==s->end) {
            s->at++;l->block_length&=~1u;
        }
        if(s->at!=s->end || ciuki_pack_cab_write(&out,l->frame,plain)) goto done;
        s->produced+=plain;at+=size;
    }
    if(at!=s->folders[f].end || s->produced!=s->bytes || l->left || out.written!=selected) goto done;
    result=0;
done:
    s->bytes=selected;s->used=0;s->release(s->allocator,l,allocation);return result;
}
#endif
