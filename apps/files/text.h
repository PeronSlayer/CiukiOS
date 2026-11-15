/* SPDX-License-Identifier: MIT -- private UTF-8 filename prefix matching. */
#ifndef CIUKI_FILES_TEXT_H
#define CIUKI_FILES_TEXT_H
/* Strict scalar decoding. Invalid sequences consume one byte and use the replacement
 * scalar. No locale-dependent libc state on the scan/UI threads. */
static inline unsigned fm_text_next(const char **text)
{
    const unsigned char *p=(const unsigned char *)*text;
    unsigned c=*p++, n=0, minimum=0;
    if (c<0x80) { if (c) *text=(const char *)p; return c; }
    if (c>=0xc2 && c<=0xdf) { c&=31; n=1; minimum=0x80; }
    else if (c>=0xe0 && c<=0xef) { c&=15; n=2; minimum=0x800; }
    else if (c>=0xf0 && c<=0xf4) { c&=7; n=3; minimum=0x10000; }
    else { (*text)++; return 0xfffd; }
    for (unsigned i=0;i<n;i++) {
        if ((p[i]&0xc0)!=0x80) { (*text)++; return 0xfffd; }
        c=(c<<6)|(p[i]&63);
    }
    if (c<minimum || c>0x10ffff || (c>=0xd800 && c<=0xdfff)) { (*text)++; return 0xfffd; }
    *text=(const char *)(p+n); return c;
}
static inline unsigned fm_text_fold(unsigned c)
{
    if ((c>='A' && c<='Z') || (c>=0xc0 && c<=0xde && c!=0xd7)) return c+32;
    if (c==0x178) return 0xff;
    return c;
}
static inline int fm_text_prefix(const char *name,const char *prefix)
{
    while (*prefix) {
        unsigned p=fm_text_next(&prefix), c=fm_text_next(&name);
        if (!c || fm_text_fold(c)!=fm_text_fold(p)) return 0;
    }
    return 1;
}
#endif
