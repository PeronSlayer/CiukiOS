/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Decode the missing binary CHM index into Wine's existing index UI.
 * No container, HTML, decompression or layout implementation here. */
#include "chm_binary.h"
#include "winhelp_wire.h"
static int wide_string(const unsigned char **at, const unsigned char *end,
                       const unsigned char **text, size_t *units)
{
    const unsigned char *p=*at;
    *text=p;
    while ((size_t)(end-p)>=2 && ciuki_wh_u16(p)) p+=2;
    if ((size_t)(end-p)<2) return 0;
    *units=(size_t)(p-*at)/2; *at=p+2; return 1;
}
int ciuki_chm_keywords(const void *input, size_t size, ciuki_chm_keyword_fn emit, void *ctx)
{
    const unsigned char *bytes=input;
    uint32_t last, blocks, block=0, previous=UINT32_MAX, emitted=0, expected;
    size_t block_size;
    if (!input || !emit || size<76 || ciuki_wh_u16(bytes)!=0x293b) return 0;
    block_size=ciuki_wh_u16(bytes+4); last=ciuki_wh_u32(bytes+26);
    blocks=ciuki_wh_u32(bytes+38); expected=ciuki_wh_u32(bytes+44);
    if (block_size<12 || !blocks || last>=blocks || blocks>(size-76)/block_size) return 0;
    for (uint32_t visited=0; visited<blocks; visited++) {
        const unsigned char *page=bytes+76+(size_t)block*block_size, *p=page+12, *end;
        unsigned free_bytes=ciuki_wh_u16(page), entries=ciuki_wh_u16(page+2);
        uint32_t next=ciuki_wh_u32(page+8);
        if (free_bytes>block_size-12 || ciuki_wh_u32(page+4)!=previous) return 0;
        end=page+block_size-free_bytes;
        for (unsigned i=0; i<entries; i++) {
            struct ciuki_chm_keyword item={0};
            unsigned see_also;
            if (!wide_string(&p,end,&item.name,&item.name_units) || (size_t)(end-p)<16) return 0;
            see_also=ciuki_wh_u16(p); item.depth=ciuki_wh_u16(p+2);
            item.char_index=ciuki_wh_u32(p+4); item.topic_count=ciuki_wh_u32(p+12); p+=16;
            if (item.char_index>item.name_units+1) return 0;
            if (see_also) {
                if (!wide_string(&p,end,&item.see_also,&item.see_also_units)) return 0;
                item.topic_count=0;
            } else {
                if (item.topic_count>(size_t)(end-p)/4) return 0;
                item.topics=p; p+=(size_t)item.topic_count*4;
            }
            if ((size_t)(end-p)<8 || emitted==UINT32_MAX) return 0;
            p+=8; emitted++;
            if (!emit(ctx,&item)) return 0;
        }
        if (p!=end) return 0;
        if (next==UINT32_MAX) return block==last && emitted==expected;
        if (next>=blocks || next==block) return 0;
        previous=block; block=next;
    }
    return 0;
}
