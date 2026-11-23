/* LZNT1, the NTFS compression codec, one 4096-byte chunk at a time.
 * Included by ntfs_ro.c (fx-ntfswrite round 2).
 *
 * Ported from Linux v6.12.118 fs/ntfs3/lznt.c
 * (https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/fs/ntfs3/lznt.c?h=v6.12.118),
 * Copyright (C) 2019-2021 Paragon Software GmbH, All rights reserved.
 * SPDX-License-Identifier: GPL-2.0 (the original file's notice; CiukiOS
 * combines it under GPL-2.0-only, see docs/licenses/linux-ntfs3-lznt-v6.12-NOTICES.txt).
 *
 * Kept from the original: the standard match finder (longest_match_std, two
 * candidates per hash slot), the table of maximum lengths and offsets per
 * position (s_max_len, s_max_off), the pair encoding (make_pair/parse_pair),
 * compress_chunk with its fallback to a stored chunk (header 0x3FFF), and
 * decompress_chunk with its bounds checks. Changes for a freestanding
 * engine without allocation:
 *  - the hash table holds 16-bit offsets in the compression unit instead of
 *    pointers (4096 slots x 2 = 16 KiB, a buffer the caller owns), filled
 *    with 0xFFFF before each unit as Linux clears its pointers: a candidate is
 *    used only when it lies in the current chunk before the current byte and
 *    its first three bytes match, as in the original;
 *  - the caller always compresses whole 4096-byte chunks into a buffer of at
 *    least 4098 bytes, so the original's short-buffer exit (-2) is not needed;
 *  - frame assembly (compress_lznt/decompress_lznt) is done by ntfs_ro.c,
 *    which keeps a unit in 16 KiB pieces; chunk headers are parsed there with
 *    the same rules (size 3 + low 12 bits, bit 15 compressed, a zero header
 *    or fewer than two bytes left ends the unit, short chunks zero-filled);
 *  - no "best" (exhaustive) compression level. */
#define LZNT_CHUNK 4096u

struct lznt {
    const uint8_t *unc, *unc_end, *best_match;
    uint32_t max_len, base;   /* base: offset of unc in the unit */
    uint16_t *hash;           /* 2 * LZNT_CHUNK unit offsets, 0xFFFF: empty */
};

static const uint16_t lznt_max_len[9]={0x1002,0x802,0x402,0x202,0x102,0x82,0x42,0x22,0x12};
static const uint16_t lznt_max_off[9]={0x10,0x20,0x40,0x80,0x100,0x200,0x400,0x800,0x1000};

static uint32_t lznt_match_len(const uint8_t *ptr, const uint8_t *end, const uint8_t *prev, uint32_t max_len)
{
    uint32_t len=0;
    while (ptr+len<end && ptr[len]==prev[len] && ++len<max_len) {}
    return len;
}
/* The candidate in slot entry h for the byte at unit offset pos, or 0. */
static const uint8_t *lznt_candidate(const struct lznt *c, uint16_t h, uint32_t pos)
{
    if (h==0xffffu || h<c->base || h>=pos) return 0;
    return c->unc+(h-c->base);
}
static uint32_t lznt_longest(const uint8_t *src, struct lznt *c)
{
    uint32_t len1=0, len2=0;
    uint32_t index=((40543u*(((((uint32_t)src[0]<<4)^src[1])<<4)^src[2]))>>4)&(LZNT_CHUNK-1);
    uint16_t *hash=&c->hash[index*2];
    uint32_t pos=c->base+(uint32_t)(src-c->unc);
    const uint8_t *p0=lznt_candidate(c,hash[0],pos), *p1=lznt_candidate(c,hash[1],pos);
    if (p0 && p0[0]==src[0] && p0[1]==src[1] && p0[2]==src[2]) {
        len1=3;
        if (c->max_len>3) len1+=lznt_match_len(src+3,c->unc_end,p0+3,c->max_len-3);
    }
    if (p1 && p1[0]==src[0] && p1[1]==src[1] && p1[2]==src[2]) {
        len2=3;
        if (c->max_len>3) len2+=lznt_match_len(src+3,c->unc_end,p1+3,c->max_len-3);
    }
    /* Compare the two matches and select the best one. */
    if (len1<len2) { c->best_match=p1; len1=len2; }
    else c->best_match=p0;
    hash[1]=hash[0]; hash[0]=(uint16_t)pos;
    return len1;
}
/* Compresses the 4096 bytes at unc (unit offset base) into cmpr (room for
 * LZNT_CHUNK+2 bytes): the chunk with its header, its size returned; *zero
 * reports that every byte was zero. */
static uint32_t lznt_compress_chunk(struct lznt *c, const uint8_t *unc, uint32_t base, uint8_t *cmpr, bool *zero)
{
    uint32_t cnt=0, idx=0;
    const uint8_t *up=unc;
    uint8_t *cp=cmpr+3, *cp2=cmpr+2, *last=cmpr+LZNT_CHUNK+2;
    uint8_t not_zero=0, ohdr=0; /* control byte: 0 a literal byte, 1 a pair */
    c->unc=unc; c->unc_end=unc+LZNT_CHUNK; c->base=base; c->max_len=lznt_max_len[0];
    while (up<c->unc_end) {
        while (unc+lznt_max_off[idx]<up) c->max_len=lznt_max_len[++idx];
        uint32_t max_len=up+3<=c->unc_end ? lznt_longest(up,c) : 0;
        if (!max_len) {
            if (cp>=last) goto stored;
            not_zero|=*cp++=*up++;
        } else if (cp+1>=last) goto stored;
        else {
            uint32_t offset=(uint32_t)(up-c->best_match);
            uint16_t t16=(uint16_t)(((offset-1)<<(12-idx))|((max_len-3)&((1u<<(12-idx))-1)));
            *cp++=(uint8_t)t16; *cp++=(uint8_t)(t16>>8);
            ohdr|=(uint8_t)(1u<<cnt);
            up+=max_len;
        }
        cnt=(cnt+1)&7;
        if (!cnt) { *cp2=ohdr; ohdr=0; cp2=cp; cp+=1; }
    }
    if (cp2<last) *cp2=ohdr;
    else cp-=1;
    {
        uint32_t size=(uint32_t)(cp-cmpr);
        uint16_t t16=(uint16_t)((size-3)|0xb000u);
        cmpr[0]=(uint8_t)t16; cmpr[1]=(uint8_t)(t16>>8);
        *zero=!not_zero; return size;
    }
stored:
    /* 0x3FFF == ((LZNT_CHUNK + 2 - 3) | 0x3000): the chunk as it is. */
    cmpr[0]=0xff; cmpr[1]=0x3f;
    for (uint32_t i=0;i<LZNT_CHUNK;i++) cmpr[2+i]=unc[i];
    *zero=false; return LZNT_CHUNK+2;
}
/* Decompresses the payload of one compressed chunk (cmpr..cmpr_end, after
 * its two-byte header) into unc (LZNT_CHUNK bytes of room): the bytes
 * produced, or -1 for a corrupt chunk. */
static int32_t lznt_decompress_chunk(uint8_t *unc, const uint8_t *cmpr, const uint8_t *cmpr_end)
{
    uint8_t *up=unc, *unc_end=unc+LZNT_CHUNK;
    uint8_t ch=*cmpr++;
    uint32_t bit=0, index=0;
    while (up<unc_end && cmpr<cmpr_end) {
        /* Correct index. */
        while (index<8u && unc+lznt_max_off[index]<up) index++;
        if (!(ch&(1u<<bit))) *up++=*cmpr++;   /* a literal byte */
        else {
            if (cmpr+1>=cmpr_end) return -1;
            uint16_t pair=(uint16_t)(cmpr[0]|(uint16_t)cmpr[1]<<8);
            cmpr+=2;
            uint32_t offset=1u+((uint32_t)pair>>(12-index));
            uint32_t length=3u+(pair&((1u<<(12-index))-1));
            if (unc+offset>up) return -1;
            if (up+length>=unc_end) length=(uint32_t)(unc_end-up);
            for (;length>0;length--,up++) *up=*(up-offset);
        }
        bit=(bit+1)&7;
        if (!bit) {
            if (cmpr>=cmpr_end) break;
            ch=*cmpr++;
        }
    }
    return (int32_t)(up-unc);
}
