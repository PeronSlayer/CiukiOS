/* SPDX-License-Identifier: MIT
 * fx-area-shell / filesperf: the ASCII fast paths of the text engine
 * (du_emoji_cluster, du_emoji_lookup, desk_text_cluster_advance) return
 * exactly what the general emoji path returns, for every ASCII pair, the
 * keycap sequences and malformed or non-ASCII neighbours. The reference is the
 * pre-optimisation algorithm, kept here verbatim. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../../../apps/desktop/theme.c"   /* includes emoji_runtime.inc: the code under test */

#ifndef EMOJI_COUNT
#define EMOJI_COUNT(a) (sizeof(a)/sizeof((a)[0]))
#endif
#ifndef EMOJI_HAS
#define EMOJI_HAS(name,cp) emoji_has(emoji_##name,EMOJI_COUNT(emoji_##name),cp)
#endif
/* ---- reference: du_emoji_cluster and du_emoji_lookup without the fast paths ---- */
static size_t ref_cluster(const char *s, size_t bytes)
{
    size_t at, used;
    unsigned cp=emoji_decode(s,bytes,&at);
    if (!at) return 0;
    if (cp<128 && cp!='#' && cp!='*' && (cp<'0' || cp>'9')) return at;
    if (!EMOJI_HAS(Emoji,cp) && !EMOJI_HAS(Extended_Pictographic,cp)) return at;
    int ep=EMOJI_HAS(Extended_Pictographic,cp), ri=emoji_ri(cp), join=0;
    while (at<bytes) {
        cp=emoji_decode(s+at,bytes-at,&used);
        if (!used) break;
        if (EMOJI_HAS(Extend,cp)) { join=0; ri=0; at+=used; continue; }
        if (cp==0x200d) { join=ep; ep=ri=0; at+=used; continue; }
        if (join && EMOJI_HAS(Extended_Pictographic,cp)) { ep=1; ri=join=0; at+=used; continue; }
        if (ri && emoji_ri(cp)) { at+=used; ri=0; continue; }
        break;
    }
    return at;
}
static int ref_lookup(const char *s, size_t bytes, size_t *used)
{
    size_t len=ref_cluster(s,bytes), first;
    if(used) *used=len;
    if(!len) return -1;
    unsigned cp=emoji_decode(s,len,&first);
    if(cp<128 && cp!='#' && cp!='*' && (cp<'0' || cp>'9')) return -1;
    if(!EMOJI_HAS(Emoji,cp) && !EMOJI_HAS(Extended_Pictographic,cp)) return -1;
    char key[128]; size_t count=0;
    int present=EMOJI_HAS(Emoji_Presentation,cp), overflow=0;
    for(size_t at=0;at<len;) {
        size_t n; unsigned c=emoji_decode(s+at,len-at,&n);
        if(c==0xfe0e) return -1;
        if(c==0xfe0f || c==0x20e3 || c==0x200d || (c>=0x1f3fb && c<=0x1f3ff)) present=1;
        if(c!=0xfe0f) { if(count+n<sizeof(key)) { memcpy(key+count,s+at,n); count+=n; } else overflow=1; }
        at+=n;
    }
    if(!present) return -1;
    key[count]=0;
    int cell=overflow ? -1 : emoji_cell(key);
    if(cell>=0) return cell;
    memcpy(key,s,first);key[first]=0;
    return emoji_cell(key);
}

static int ref_advance(int font, const char *s, size_t *used)
{
    int cell=ref_lookup(s,(size_t)-1,used);
    size_t scalar; unsigned cp=desk_utf8_decode(s,&scalar);
    return cell>=0 ? desk_emoji_size(font) : desk_text_advance(font,cp);
}
static unsigned checked;
static void same(const char *s, size_t bytes)
{
    if (bytes==(size_t)-1) {
        static const int fonts[]={DESK_FONT_UI,DESK_FONT_BOLD,DESK_FONT_TITLE};
        for (unsigned f=0;f<sizeof(fonts)/sizeof(*fonts);f++) {
            size_t a=0,b=0; int wa=desk_text_cluster_advance(fonts[f],s,&a), wb=ref_advance(fonts[f],s,&b);
            assert(wa==wb && a==b);
        }
    }
    size_t u1=0,u2=0;
    assert(du_emoji_cluster(s,bytes)==ref_cluster(s,bytes));
    int a=du_emoji_lookup(s,bytes,&u1), b=ref_lookup(s,bytes,&u2);
    assert(a==b && u1==u2);
    checked++;
}
int main(void)
{
    char two[3];
    /* Every printable and control ASCII byte followed by every ASCII byte, NUL-terminated and bounded. */
    for (unsigned a=1;a<128;a++) for (unsigned b=0;b<128;b++) {
        two[0]=(char)a; two[1]=(char)b; two[2]=0;
        same(two,(size_t)-1); same(two,2); same(two,1);
    }
    /* Keycaps, variation selectors, ZWJ, regional indicators, skin tones, malformed bytes after ASCII. */
    static const char *const tail[] = {"\xef\xb8\x8f", "\xe2\x83\xa3", "\xef\xb8\x8f\xe2\x83\xa3", "\xef\xb8\x8e", "\xe2\x80\x8d", "\xf0\x9f\x8f\xbd",
        "\xf0\x9f\x87\xa6", "\xf0\x9f\x98\x80", "\xc3\xa9", "\x80", "\xff", "\xe2\x83", "\xf0\x9f", "x", " ", "\xe2\x80\xa6"};
    for (unsigned a=1;a<128;a++) for (unsigned k=0;k<sizeof(tail)/sizeof(*tail);k++) {
        char text[16]; snprintf(text,sizeof(text),"%c%s",(char)a,tail[k]);
        same(text,(size_t)-1); same(text,strlen(text)); if (strlen(text)>1) same(text,strlen(text)-1);
    }
    /* Whole file names and a few emoji strings, from every offset. */
    static const char *const names[] = {"mfc42.dll", "ole32.dll", "msvcrt20.dll", "1st#2*3.txt", "#hash", "*star", "9", "0\xef\xb8\x8f\xe2\x83\xa3 zero", "a\xf0\x9f\x98\x80z",
        "\xf0\x9f\x87\xae\xf0\x9f\x87\xb9", "\xf0\x9f\x91\xa8\xe2\x80\x8d\xf0\x9f\x91\xa9", "Letter 04.doc"};
    for (unsigned n=0;n<sizeof(names)/sizeof(*names);n++)
        for (size_t at=0;names[n][at];at++) { same(names[n]+at,(size_t)-1); same(names[n]+at,strlen(names[n]+at)); }
    printf("PASS text fast paths: %u cluster/lookup comparisons equal the general emoji path\n", checked);
    /* filesperf2: desk_text_measure_n and desk_text_fit_chars read printable ASCII advances from the
     * per-thread memo; they equal the per-cluster sum (desk_text_cluster_advance, checked above) for
     * every font, at 100 % and with the text zoom changed between calls (the memo is re-keyed). */
    unsigned measured=0;
    static const int zooms[]={100,125,75,150,100};
    for (unsigned z=0;z<sizeof(zooms)/sizeof(*zooms);z++) {
        desk_text_zoom_set(zooms[z]);
        for (int base=0;base<DESK_FONTS;base++) for (int zoomed=0;zoomed<2;zoomed++) {
            int font=zoomed ? desk_font_zoomed(base) : base;
            for (unsigned n=0;n<sizeof(names)/sizeof(*names);n++) for (size_t at=0;names[n][at];at++) {
                const char *t=names[n]+at; int sum=0; size_t clusters=0;
                for (const char *q=t;*q;clusters++) {
                    size_t used; sum+=desk_text_cluster_advance(font,q,&used); q+=used;
                    int partial=desk_text_measure_n(font,t,clusters+1);
                    int expect=0; const char *r=t; for (size_t k=0;k<=clusters;k++) { size_t u; expect+=desk_text_cluster_advance(font,r,&u); r+=u; }
                    assert(partial==expect);
                }
                assert(desk_text_measure(font,t)==sum);
                for (int width=-1;width<=sum+2;width++) {
                    size_t fit=0; int w=0; const char *q=t;
                    while (*q) { size_t used; int a=desk_text_cluster_advance(font,q,&used); if (w+a>width) break; w+=a; q+=used; fit++; }
                    assert(desk_text_fit_chars(font,t,width)==fit);
                }
                measured++;
            }
        }
    }
    desk_text_zoom_set(100);
    printf("PASS text measure memo: %u strings measured and fitted equal to the per-cluster advances (fonts, text zoom 75-150 %%)\n", measured);
    return 0;
}
