/* SPDX-License-Identifier: MIT
 * Shared by every theme/text user; included once by theme.c. */
#include "../libdeskui/emoji.h"
#include <stdlib.h>
#include "emoji_data.inc"
#ifndef CIUKI_EMOJI_DIR
#define CIUKI_EMOJI_DIR "/System/Fonts"
#endif
#define EMOJI_COUNT(a) (sizeof(a)/sizeof((a)[0]))

static int emoji_has(const struct emoji_range *ranges, size_t count, unsigned cp)
{
    size_t lo=0, hi=count;
    while (lo<hi) { size_t mid=lo+(hi-lo)/2;
        if (cp<ranges[mid].first) hi=mid;
        else if (cp>ranges[mid].last) lo=mid+1;
        else return 1;
    }
    return 0;
}
#define EMOJI_HAS(name,cp) emoji_has(emoji_##name,EMOJI_COUNT(emoji_##name),cp)
static int emoji_ri(unsigned cp) { return cp>=0x1f1e6 && cp<=0x1f1ff; }

/* Strict bounded decoder: malformed encodings make progress one byte at a
 * time, including overlong encodings, surrogates and truncated input. */
static unsigned emoji_decode(const char *s, size_t n, size_t *used)
{
    *used=0;
    if (!n || !s || !*s) return 0;
    const unsigned char *p=(const unsigned char *)s;
    unsigned c=p[0], need=c<128 ? 1 : c>=0xc2 && c<=0xdf ? 2 : c>=0xe0 && c<=0xef ? 3 : c>=0xf0 && c<=0xf4 ? 4 : 0;
    *used=1;
    if (!need || need>n) return 0xfffd;
    if (need==1) return c;
    c&=need==2 ? 31u : need==3 ? 15u : 7u;
    for (unsigned k=1;k<need;k++) {
        if ((p[k]&0xc0)!=0x80) return 0xfffd;
        c=(c<<6)|(p[k]&63u);
    }
    if ((need==2 && c<128) || (need==3 && c<2048) || (need==4 && c<65536) ||
        c>0x10ffff || (c>=0xd800 && c<=0xdfff)) return 0xfffd;
    *used=need; return c;
}
size_t du_emoji_cluster(const char *s, size_t bytes)
{
    size_t at, used;
    unsigned cp=emoji_decode(s,bytes,&at);
    if (!at) return 0;
    if (cp<128 && cp!='#' && cp!='*' && (cp<'0' || cp>'9')) return at;
    /* filesperf: a digit, '#' or '*' starts a keycap only when a non-ASCII
     * extender follows; file names are full of digits, so the common case
     * (ASCII or the end next) skips the property tables. Same result. */
    if (cp<128 && (at>=bytes || (unsigned char)s[at]<0x80)) return at;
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

static size_t emoji_scalar_prev(const char *s, size_t p)
{
    if (!p) return 0;
    size_t at=p-1, used;
    if(!s[at]) return at;
    while (at && p-at<4 && ((unsigned char)s[at]&0xc0)==0x80) at--;
    emoji_decode(s+at,p-at,&used);
    return used==p-at ? at : p-1;
}
size_t du_emoji_previous(const char *s, size_t p)
{
    if (!p) return 0;
    size_t at=emoji_scalar_prev(s,p), used;
    unsigned cp=emoji_decode(s+at,p-at,&used);
    if (cp<128) return at;
    /* Find a local candidate run, then apply the forward rules. This also
     * handles a position inside a cluster. ASCII text is never rescanned. */
    size_t start=at;
    while (start) {
        size_t prev=emoji_scalar_prev(s,start);
        unsigned before=emoji_decode(s+prev,start-prev,&used);
        if (!EMOJI_HAS(Extend,cp) && cp!=0x200d && before!=0x200d && !(emoji_ri(cp) && emoji_ri(before))) break;
        start=prev; cp=before;
    }
    size_t last=start;
    while (start<p) {
        last=start; size_t n=du_emoji_cluster(s+start,p-start);
        start+=n ? n : 1;
    }
    return last;
}
static int emoji_cell(const char *s)
{
    size_t lo=0,hi=EMOJI_COUNT(emoji_keys);
    while(lo<hi) { size_t mid=lo+(hi-lo)/2; int cmp=strcmp(s,emoji_keys[mid]);
        if(cmp<0) hi=mid; else if(cmp>0) lo=mid+1; else return (int)mid;
    }
    return -1;
}
int du_emoji_lookup(const char *s, size_t bytes, size_t *used)
{
    size_t len=du_emoji_cluster(s,bytes), first;
    if(used) *used=len;
    if(len<=1) return -1;   /* one byte is ASCII: an emoji needs FE0F/20E3/ZWJ, never a lone scalar below 128 */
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
unsigned du_emoji_count(void) { return EMOJI_COUNT(emoji_metadata); }
unsigned du_emoji_category_count(void) { return EMOJI_COUNT(emoji_categories); }
const char *du_emoji_category_name(unsigned category)
{ return category<EMOJI_COUNT(emoji_categories) ? emoji_categories[category] : NULL; }
int du_emoji_get(unsigned index, const char *language, struct du_emoji_entry *out)
{
    if(index>=EMOJI_COUNT(emoji_metadata) || !out) return 0;
    const struct emoji_meta *m=&emoji_metadata[index]; int it=language && !strcmp(language,"it");
    *out=(struct du_emoji_entry){m->cell,m->category,m->sequence,it ? m->it_name : m->en_name,it ? m->it_keys : m->en_keys};
    return 1;
}

/* ECA1: LE header (magic,size,cells,total), cells+1 LE byte offsets, then
 * cells of (u8 run length, RGBA8). Each cell covers exactly size*size pixels.
 * All lengths/offsets/runs are validated before the cache becomes visible. */
struct emoji_atlas { unsigned char *data; unsigned size; int attempted; };
static struct emoji_atlas emoji_atlases[3];
static unsigned emoji_u32(const unsigned char *p)
{ return (unsigned)p[0]|(unsigned)p[1]<<8|(unsigned)p[2]<<16|(unsigned)p[3]<<24; }
static struct emoji_atlas *emoji_load(unsigned size)
{
    unsigned which=size<=16 ? 0 : size<=20 ? 1 : 2;
    struct emoji_atlas *a=&emoji_atlases[which];
    int state=__atomic_load_n(&a->attempted,__ATOMIC_ACQUIRE);
    if(state==2) return a;
    if(state==1) return NULL;
    int expected=0;
    if(!__atomic_compare_exchange_n(&a->attempted,&expected,1,0,__ATOMIC_ACQUIRE,__ATOMIC_ACQUIRE))
        return expected==2 ? a : NULL;
    a->size=which==0 ? 16 : which==1 ? 20 : 24;
    char path[256];snprintf(path,sizeof(path),"%s/emoji-%u.eca",CIUKI_EMOJI_DIR,a->size);
    FILE *f=fopen(path,"rb");
    if(!f) {__atomic_store_n(&a->attempted,2,__ATOMIC_RELEASE);return a;}
    unsigned char head[16], *data=NULL;
    if(fread(head,1,16,f)!=16 || memcmp(head,"ECA1",4) || emoji_u32(head+4)!=a->size || emoji_u32(head+8)!=EMOJI_COUNT(emoji_keys)) goto end;
    unsigned total=emoji_u32(head+12), table=16+4*(EMOJI_COUNT(emoji_keys)+1);
    if(total<table || total>table+EMOJI_COUNT(emoji_keys)*a->size*a->size*5u) goto end;
    data=malloc(total);if(!data) goto end;
    memcpy(data,head,16);
    if(fread(data+16,1,total-16,f)!=total-16 || fgetc(f)!=EOF || ferror(f)) goto bad;
    if(emoji_u32(data+16)!=table || emoji_u32(data+16+4*EMOJI_COUNT(emoji_keys))!=total) goto bad;
    for(unsigned k=0;k<EMOJI_COUNT(emoji_keys);k++) {
        unsigned from=emoji_u32(data+16+4*k), to=emoji_u32(data+20+4*k), pixels=0;
        if(from<table || from>to || to>total || (to-from)%5) goto bad;
        for(unsigned at=from;at<to;at+=5) {
            if(!data[at] || pixels+data[at]>a->size*a->size) goto bad;
            pixels+=data[at];
        }
        if(pixels!=a->size*a->size) goto bad;
    }
    a->data=data;goto end;
bad:
    free(data);
end:
    if(fclose(f) && a->data) {free(a->data);a->data=NULL;}
    __atomic_store_n(&a->attempted,2,__ATOMIC_RELEASE);
    return a;
}
int desk_emoji_size(int font)
{
    const struct desk_font *f=desk_font(font);
    int line=f->ascent+f->descent;
    return desk_font_scale(font,line<16 ? 16 : line);
}
/* Paint exactly the caller's measured square, clipped before touching pixels.
 * Success means a recognised emoji, even if a missing atlas used replacement. */
void desk_emoji_paint(struct desk_paint *p, int cell, int x, int baseline, int size, uint32_t ink)
{
    if(cell<0 || (unsigned)cell>=EMOJI_COUNT(emoji_keys) || size<=0) return;
    int top=baseline-size+2;
    int64_t left=x, right=(int64_t)x+size, y0=top, y1=(int64_t)top+size;
    if(left<p->cx)left=p->cx;
    if(left<0)left=0;
    if(y0<p->cy)y0=p->cy;
    if(y0<0)y0=0;
    if(right>(int64_t)p->cx+p->cw)right=(int64_t)p->cx+p->cw;
    if(right>p->width)right=p->width;
    if(y1>(int64_t)p->cy+p->ch)y1=(int64_t)p->cy+p->ch;
    if(y1>p->height)y1=p->height;
    if(left>=right || y0>=y1) return;
    struct emoji_atlas *a=emoji_load((unsigned)size);
    if(!a || !a->data) {
        desk_paint_fill(p,x+2,top+2,size-4,1,ink);
        desk_paint_fill(p,x+2,top+size-3,size-4,1,ink);
        desk_paint_fill(p,x+2,top+2,1,size-4,ink);
        desk_paint_fill(p,x+size-3,top+2,1,size-4,ink);
        return;
    }
    unsigned offset=emoji_u32(a->data+16+4*(unsigned)cell), stop=emoji_u32(a->data+20+4*(unsigned)cell);
    /* A fixed, bounded cell stack buffer avoids per-glyph heap allocation. */
    uint32_t pixels[24*24];unsigned n=0;
    for(unsigned at=offset;at<stop;at+=5) {
        const unsigned char *r=a->data+at;
        uint32_t rgba=(uint32_t)r[1]<<16|(uint32_t)r[2]<<8|r[3]|(uint32_t)r[4]<<24;
        for(unsigned k=0;k<r[0];k++)pixels[n++]=rgba;
    }
    for(int64_t y=y0;y<y1;y++)for(int64_t col=left;col<right;col++) {
        unsigned sy=(unsigned)(y-top)*a->size/(unsigned)size,sx=(unsigned)(col-x)*a->size/(unsigned)size;
        uint32_t rgba=pixels[sy*a->size+sx];
        uint32_t *dst=p->pixels+(size_t)y*p->width+(size_t)col;
        if(rgba>>24) *dst=desk_mix(rgba,*dst,rgba>>24);
    }
}
#undef EMOJI_HAS
#undef EMOJI_COUNT
