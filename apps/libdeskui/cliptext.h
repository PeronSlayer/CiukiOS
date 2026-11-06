/* Private desktop clipboard conversion, shared by native and Win32 clients.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef DESK_CLIPTEXT_H
#define DESK_CLIPTEXT_H
#include "../../third_party/wine/clipboard/codepages.h"

static const struct clip_cp *clip_text_page(unsigned lcid, unsigned format)
{
    unsigned id=0;
    for (unsigned i=0;i<sizeof(clip_cp_locales)/sizeof(*clip_cp_locales);i++)
        if (clip_cp_locales[i].lcid==(lcid&0xffff)) {
            id=format==7 ? clip_cp_locales[i].oem : clip_cp_locales[i].ansi;
            break;
        }
    for (unsigned i=0;i<sizeof(clip_cp_pages)/sizeof(*clip_cp_pages);i++)
        if (clip_cp_pages[i].id==id) return &clip_cp_pages[i];
    return NULL;
}
static unsigned clip_text_read(const struct clip_cp *page, const unsigned char *data,
                               unsigned bytes, unsigned *at)
{
    unsigned c=data[(*at)++];
    unsigned lead=clip_cp_blocks[page->dbcs][c];
    if (lead) {
        if (*at==bytes || !data[*at]) return 0xfffd;
        return clip_cp_blocks[lead][data[(*at)++]];
    }
    return clip_cp_blocks[page->single][c];
}
static unsigned clip_text_write(const struct clip_cp *page, unsigned c)
{
    return clip_cp_blocks[clip_cp_blocks[page->reverse][c>>8]][c&255];
}
static int synth(struct clip_item *p, unsigned f, void **out, uint32_t *bytes,
                  unsigned locale)
{
    const struct clip_cp *source=p->format==13 ? NULL : clip_text_page(locale,p->format);
    const struct clip_cp *target=f==13 ? NULL : clip_text_page(locale,f);
    if ((p->format!=13 && !source) || (f!=13 && !target)) return -EINVAL;
    unsigned terminator=f==13 ? 2 : 1;
    unsigned char *result=NULL;
    /* Measure first: DBCS may expand a Unicode unit to two bytes. Neither
     * a source-byte count nor a fixed 64K temporary bounds that output. */
    for (unsigned pass=0;pass<2;pass++) {
        unsigned n=0;
        for (unsigned at=0;at<p->bytes;) {
            unsigned c;
            if (p->format==13) { c=p->data[at]|(unsigned)p->data[at+1]<<8; at+=2; }
            else c=clip_text_read(source,p->data,p->bytes,&at);
            if (!c) break;
            unsigned encoded=c,step=2;
            if (f!=13) {
                if (p->format==13 && c>=0xd800 && c<=0xdbff && at+1<p->bytes) {
                    unsigned low=p->data[at]|(unsigned)p->data[at+1]<<8;
                    if (low>=0xdc00 && low<=0xdfff) at+=2;
                }
                encoded=clip_text_write(target,c); step=encoded>255 ? 2 : 1;
            }
            if (n>DESK_CLIP_ITEM_MAX-terminator-step) { free(result); return -ENOMEM; }
            if (result) {
                if (f==13) { result[n]=encoded; result[n+1]=encoded>>8; }
                else if (step==2) { result[n]=encoded>>8; result[n+1]=encoded; }
                else result[n]=encoded;
            }
            n+=step;
        }
        if (!pass) { result=malloc(n+terminator); if (!result) return -ENOMEM; }
        else {
            memset(result+n,0,terminator); *out=result; *bytes=n+terminator;
        }
    }
    return 0;
}
#endif
