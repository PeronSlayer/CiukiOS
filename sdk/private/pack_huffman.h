/* Authored bounded KWAJ LZH/MSZIP decoding. Included after the private stream
 * primitives, never an independent SDK ABI. Sources/decisions are recorded in
 * docs/design/ndis-driver-pack-install.md. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_PRIVATE_PACK_HUFFMAN_H
#define CIUKI_PRIVATE_PACK_HUFFMAN_H
/* Return 1 for bit EOF, -1 for an I/O failure; LZH alone has implicit EOF. */
static inline int ciuki_pack_bits(struct ciuki_pack_stream *s,unsigned n,int lsb,unsigned *out)
{
    unsigned value=0;
    for(unsigned i=0;i<n;i++) {
        if(!s->bit_count) {
            uint8_t byte;
            if(s->at==s->end) return 1;
            if(ciuki_pack_byte(s,&byte)) return -1;
            s->bit_byte=byte;s->bit_count=8;
        }
        unsigned bit=lsb?(s->bit_byte>>(8-s->bit_count))&1u:(s->bit_byte>>(s->bit_count-1))&1u;
        s->bit_count--;if(lsb) value|=bit<<i;else value=(value<<1)|bit;
    }
    *out=value;return 0;
}
/* mode 0: complete tree; 1: also permit a sole one-bit symbol; 2: also empty
 * (DEFLATE permits an unused empty distance alphabet). Never oversubscribed. */
static inline int ciuki_pack_tree(struct ciuki_pack_stream *s,unsigned tree,const uint8_t *lengths,unsigned n,unsigned mode)
{
    uint16_t next[16]={0};unsigned count=0;int left=1;
    memset(&s->trees[tree],0,sizeof(s->trees[tree]));
    if(n>288) return -1;
    for(unsigned i=0;i<n;i++) {
        if(lengths[i]>15) return -1;
        if(lengths[i]) { s->trees[tree].counts[lengths[i]]++;count++; }
    }
    for(unsigned bit=1;bit<=15;bit++) {
        left=left*2-s->trees[tree].counts[bit];if(left<0) return -1;
        if(bit<15) next[bit+1]=next[bit]+s->trees[tree].counts[bit];
    }
    if(left && !(mode && count==1 && s->trees[tree].counts[1]) && !(mode==2 && !count)) return -1;
    for(unsigned i=0;i<n;i++) if(lengths[i]) s->trees[tree].symbols[next[lengths[i]]++]=(uint16_t)i;
    return 0;
}
static inline int ciuki_pack_symbol(struct ciuki_pack_stream *s,unsigned tree,int lsb,unsigned *out)
{
    unsigned code=0,first=0,index=0;
    for(unsigned bit=1;bit<=15;bit++) {
        unsigned value;int r=ciuki_pack_bits(s,1,lsb,&value);if(r) return r;
        code=(code<<1)|value;unsigned count=s->trees[tree].counts[bit];
        if(code>=first && code-first<count) { *out=s->trees[tree].symbols[index+code-first];return 0; }
        index+=count;first=(first+count)<<1;
    }
    return -1;
}
static inline int ciuki_pack_lzh(struct ciuki_pack_stream *s,ciuki_pack_write write,void *ctx)
{
    unsigned kinds[6],run=0;
    static const unsigned sizes[5]={16,16,32,64,256};
    for(unsigned i=0;i<6;i++) if(ciuki_pack_bits(s,4,0,&kinds[i])) return -1;
    for(unsigned tree=0;tree<5;tree++) {
        unsigned n=sizes[tree],kind=kinds[tree],length=0;
        if(kind>3) return -1;
        for(unsigned i=0;i<n;i++) {
            if(!kind) length=tree<2?4:tree==2?5:tree==3?6:8;
            else if(!i || kind==3) { if(ciuki_pack_bits(s,4,0,&length)) return -1; }
            else if(kind==1) {
                unsigned select;if(ciuki_pack_bits(s,1,0,&select)) return -1;
                if(select) {
                    if(ciuki_pack_bits(s,1,0,&select)) return -1;
                    if(select) { if(ciuki_pack_bits(s,4,0,&length)) return -1; }
                    else length++;
                }
            } else {
                unsigned select;if(ciuki_pack_bits(s,2,0,&select)) return -1;
                if(select==3) { if(ciuki_pack_bits(s,4,0,&length)) return -1; }
                else { if(!select && !length) return -1;length=length+select-1; }
            }
            if(length>15) return -1;s->lengths[i]=(uint8_t)length;
        }
        if(ciuki_pack_tree(s,tree,s->lengths,n,0)) return -1;
    }
    uint32_t boundary=s->at*8-s->bit_count;
    for(;;) {
        unsigned length,value;int r=ciuki_pack_symbol(s,run?1:0,0,&length);
        if(r<0) return -1;if(r) break;
        if(length) {
            unsigned low;r=ciuki_pack_symbol(s,3,0,&value);
            if(r<0) return -1;if(r) break;
            r=ciuki_pack_bits(s,6,0,&low);if(r<0) return -1;if(r) break;
            unsigned distance=(value<<6)|low;length+=2;run=0;
            if(length>s->bytes-s->produced) return -1;
            for(unsigned i=0;i<length;i++)
                if(ciuki_pack_emit(s,s->window[(s->window_at+4096-distance)&4095],write,ctx)) return -1;
            boundary=s->at*8-s->bit_count;
        } else {
            r=ciuki_pack_symbol(s,2,0,&length);if(r<0) return -1;if(r) break;
            length++;run=length!=32;
            for(unsigned i=0;i<length;i++) {
                r=ciuki_pack_symbol(s,4,0,&value);if(r<0) return -1;if(r) goto done;
                if(ciuki_pack_emit(s,(uint8_t)value,write,ctx)) return -1;
                boundary=s->at*8-s->bit_count;
            }
        }
    }
done:
    if(s->end*8-boundary>7) return -1; /* at most one byte's final padding */
    if(s->used && write(ctx,s->output,s->used)) return -1;s->used=0;return 0;
}
static inline int ciuki_pack_deflate(struct ciuki_pack_stream *s,uint32_t start,ciuki_pack_write write,void *ctx)
{
    static const uint16_t lengths[29]={3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258};
    static const uint16_t distances[30]={1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577};
    static const uint8_t order[19]={16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15};
    unsigned final=0;
    do {
        unsigned kind;if(ciuki_pack_bits(s,1,1,&final) || ciuki_pack_bits(s,2,1,&kind)) return -1;
        if(!kind) {
            unsigned length,inverse;s->bit_count=0;
            if(ciuki_pack_bits(s,16,1,&length) || ciuki_pack_bits(s,16,1,&inverse) ||
               (length^inverse)!=65535 || length>32768-(s->produced-start)) return -1;
            for(unsigned i=0;i<length;i++) {
                unsigned byte;if(ciuki_pack_bits(s,8,1,&byte) || ciuki_pack_emit(s,(uint8_t)byte,write,ctx)) return -1;
            }
            continue;
        }
        if(kind==3) return -1;
        if(kind==1) {
            for(unsigned i=0;i<288;i++) s->lengths[i]=i<144?8:i<256?9:i<280?7:8;
            if(ciuki_pack_tree(s,0,s->lengths,288,0)) return -1;
            memset(s->lengths,5,32);if(ciuki_pack_tree(s,1,s->lengths,32,0)) return -1;
        } else {
            unsigned nl,nd,nc,value;
            if(ciuki_pack_bits(s,5,1,&nl) || ciuki_pack_bits(s,5,1,&nd) || ciuki_pack_bits(s,4,1,&nc)) return -1;
            nl+=257;nd++;nc+=4;if(nl>286) return -1;
            memset(s->lengths,0,19);
            for(unsigned i=0;i<nc;i++) { if(ciuki_pack_bits(s,3,1,&value)) return -1;s->lengths[order[i]]=(uint8_t)value; }
            if(ciuki_pack_tree(s,2,s->lengths,19,0)) return -1;
            for(unsigned at=0;at<nl+nd;) {
                if(ciuki_pack_symbol(s,2,1,&value)) return -1;
                if(value<16) s->lengths[at++]=(uint8_t)value;
                else {
                    unsigned extra,count,previous=value==16?(at?s->lengths[at-1]:16):0;
                    if(previous>15 || ciuki_pack_bits(s,value==16?2:value==17?3:7,1,&extra)) return -1;
                    count=extra+(value==18?11:3);if(count>nl+nd-at) return -1;
                    while(count--) s->lengths[at++]=(uint8_t)previous;
                }
            }
            if(!s->lengths[256] || ciuki_pack_tree(s,0,s->lengths,nl,1) ||
               ciuki_pack_tree(s,1,s->lengths+nl,nd,2)) return -1;
        }
        for(;;) {
            unsigned value;if(ciuki_pack_symbol(s,0,1,&value)) return -1;
            if(value==256) break;
            if(value<256) {
                if(s->produced-start==32768 || ciuki_pack_emit(s,(uint8_t)value,write,ctx)) return -1;
            } else {
                unsigned extra,code,distance;
                if(value>285) return -1;code=value-257;
                unsigned bits=code<8 || code==28?0:(code-4)/4;
                if(ciuki_pack_bits(s,bits,1,&extra)) return -1;
                unsigned length=lengths[code]+extra;
                if(ciuki_pack_symbol(s,1,1,&code) || code>29) return -1;
                bits=code<4?0:code/2-1;
                if(ciuki_pack_bits(s,bits,1,&extra)) return -1;
                distance=distances[code]+extra;
                if(distance>s->produced || length>32768-(s->produced-start) || length>s->bytes-s->produced) return -1;
                for(unsigned i=0;i<length;i++)
                    if(ciuki_pack_emit(s,s->window[(s->window_at+32768-distance)&32767],write,ctx)) return -1;
            }
        }
    } while(!final);
    s->bit_count=0;return s->at==s->end && s->produced>start?0:-1;
}
static inline int ciuki_pack_huffman(struct ciuki_pack_stream *s,ciuki_pack_write write,void *ctx)
{
    if(s->compressed==4) return ciuki_pack_lzh(s,write,ctx);
    uint32_t previous=32768;
    for(;;) {
        uint8_t a,b;if(ciuki_pack_byte(s,&a) || ciuki_pack_byte(s,&b)) return -1;
        unsigned size=(unsigned)a|((unsigned)b<<8);if(!size) break;
        if(size<3 || size>s->source_bytes-s->at || previous!=32768) return -1;
        s->end=s->at+size;
        if(ciuki_pack_byte(s,&a) || ciuki_pack_byte(s,&b) || a!='C' || b!='K') return -1;
        uint32_t start=s->produced;
        if(ciuki_pack_deflate(s,start,write,ctx)) return -1;
        previous=s->produced-start;s->end=s->source_bytes;
    }
    if(s->at!=s->source_bytes) return -1;
    if(s->used && write(ctx,s->output,s->used)) return -1;s->used=0;return 0;
}
#endif
