/* SPDX-License-Identifier: MIT
 * Desktop-owned clipboard. See docs/design/system-clipboard.md. */
#include "clipstore.h"
#include "dibparse.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include "../../sdk/libreg/casefold.h"

static void changed(struct clip_store *s) { if (!++s->sequence) ++s->sequence; s->dirty=1; }
void clip_init(struct clip_store *s) { memset(s,0,sizeof(*s)); s->locale=0x409; }
static void clear(struct clip_store *s)
{ for (unsigned i=0;i<s->count;i++) free(s->items[i].data); s->count=s->bytes=0; }
void clip_destroy(struct clip_store *s)
{ clear(s); for (unsigned i=0;i<s->names;i++) free(s->registered[i]); clip_init(s); }
void clip_disconnect(struct clip_store *s, uint32_t client)
{
    if (s->opener==client) s->opener=s->open_token=0;
    if (s->owner!=client) return;
    for (unsigned i=0;i<s->count;) {
        if (s->items[i].delayed || s->items[i].format==0x80) { memmove(s->items+i,s->items+i+1,(s->count-i-1)*sizeof(*s->items)); s->count--; changed(s); }
        else i++;
    }
    s->owner=s->token=0;
}
static struct clip_item *item(struct clip_store *s, unsigned f)
{ for (unsigned i=0;i<s->count;i++) if (s->items[i].format==f) return &s->items[i]; return NULL; }
static int text(unsigned f) { return f==1 || f==7 || f==13; }
static int valid_format(const struct clip_store *s, unsigned f)
{
    return (f>=1 && f<=17) || (f>=0x80 && f<=0x83) || f==0x8e ||
           (f>=0x200 && f<=0x2ff) || (f>=0xc000 && f<0xc000+s->names);
}
/* Validated UTF-8, Unicode full folding without normalization, matching the
 * registry atom namespace (sdk/libreg/casefold.h). */
struct name_cursor { const unsigned char *s; uint32_t pending[3]; unsigned at; };
static uint32_t name_fold(struct name_cursor *p)
{
    if (p->at<3 && p->pending[p->at]) return p->pending[p->at++];
    unsigned c=*p->s++; if (!c) return 0;
    if (c>=128) {
        unsigned n=c<0xe0 ? 1 : c<0xf0 ? 2 : 3;
        c&=(1u<<(6-n))-1;
        while (n--) c=(c<<6)|(*p->s++&63);
    }
    size_t lo=0,hi=sizeof(folds)/sizeof(*folds);
    while (lo<hi) { size_t m=(lo+hi)/2; if (folds[m].from<c) lo=m+1; else hi=m; }
    memset(p->pending,0,sizeof(p->pending)); p->at=1;
    if (lo<sizeof(folds)/sizeof(*folds) && folds[lo].from==c) {
        memcpy(p->pending,folds[lo].to,sizeof(p->pending)); c=p->pending[0];
    }
    return c;
}
static int name_equal(const char *a,const char *b)
{
    struct name_cursor x={.s=(const unsigned char *)a},y={.s=(const unsigned char *)b};
    for (;;) { unsigned c=name_fold(&x),d=name_fold(&y); if (c!=d) return 0; if (!c) return 1; }
}
#include "cliptext.h"
static int put(struct clip_store *s, const struct desk_clip_wire *w, const void *data)
{
    struct clip_item *p=item(s,w->format);
    if (!valid_format(s,w->format) || (w->bytes && !data) || w->bytes>DESK_CLIP_ITEM_MAX ||
        (w->flags&~7u) || (w->flags&(w->flags-1)) || ((w->flags&(DESK_CLIP_DELAYED|DESK_CLIP_RENDERING)) && w->bytes)) return -EINVAL;
    /* fx-explorerperf round 4: an asynchronous render. RENDERING marks the owner's delayed format (nothing changes on
     * the clipboard); a zero-byte RENDERED answer to it declines (below). */
    if (w->flags==DESK_CLIP_RENDERING) {
        if (!p || !p->delayed) return -EINVAL;
        p->rendering=1; p->declined=0; return 0;
    }
    /* fx-explorerperf round 5: a zero-byte RENDERED answer declines any delayed format (protocol.h: "zero bytes
     * declines"; the runtimes send it when the owner returns without rendering), not only one marked RENDERING: its
     * waiting GET answers -ENOENT at once instead of meeting DESK_CLIP_RENDER_NS.
     * Round 6 (lead decision 3, follow Windows): the format stays listed, as after a WM_RENDERFORMAT that returns without
     * SetClipboardData (GetClipboardData returns NULL; EnumClipboardFormats still lists the format and the next
     * GetClipboardData sends WM_RENDERFORMAT again). Nothing on the clipboard changes (no sequence step); the decline
     * answers the GET in progress only (cleared by that GET, the next OPEN or CLOSE). */
    if (w->flags==DESK_CLIP_RENDERED && !w->bytes && p && p->delayed) {
        p->rendering=0; p->declined=1; return 0;
    }
    if (w->format==0x80 && (w->bytes || w->flags!=DESK_CLIP_DELAYED)) return -EINVAL;
    if ((w->flags&2) && (!p || !p->delayed)) return -EINVAL;
    if (!(w->flags&1) && text(w->format)) {
        if (w->format==13 ? w->bytes<2 || (w->bytes&1) || ((const unsigned char *)data)[w->bytes-1] || ((const unsigned char *)data)[w->bytes-2] :
            !w->bytes || ((const unsigned char *)data)[w->bytes-1]) return -EINVAL;
    }
    if (w->format==16 && !(w->flags&1) && w->bytes!=4) return -EINVAL;
    if (!p && s->count==DESK_CLIP_FORMATS_MAX) return -ENOMEM;
    unsigned old=p ? p->bytes : 0;
    if (w->bytes>DESK_CLIP_BYTES_MAX-(s->bytes-old)) return -ENOMEM;
    void *copy=w->bytes ? malloc(w->bytes) : NULL;
    if (w->bytes && !copy) return -ENOMEM;
    if (copy) memcpy(copy,data,w->bytes);
    if (!p) p=&s->items[s->count++]; else free(p->data);
    *p=(struct clip_item){w->format,w->bytes,copy,!!(w->flags&1) && w->format!=0x80,0,0};
    s->bytes=s->bytes-old+w->bytes; changed(s); return 0;
}
static void add_format(struct desk_clip_wire *r, unsigned f)
{ for (unsigned i=0;i<r->count;i++) if (r->formats[i]==f) return; if (r->count<DESK_CLIP_LIST_MAX) r->formats[r->count++]=f; }
int clip_request(struct clip_store *s, uint32_t client, const struct desk_clip_wire *w,
                 const void *data, struct desk_clip_wire *r, void **out)
{
    *out=NULL; memset(r,0,sizeof(*r)); r->serial=w->serial; r->kind=DESK_CLIP_REPLY; r->op=w->op; r->format=w->format;
    int error=0;
    switch (w->op) {
    case DESK_CLIP_OPEN:
        if (s->opener) error=-EBUSY; else { s->opener=client; s->open_token=w->token; for (unsigned i=0;i<s->count;i++) s->items[i].declined=0; } break;
    case DESK_CLIP_QUERY:
        r->bytes=s->owner ? DESK_CLIP_OWNER|(s->owner==client ? DESK_CLIP_MINE : 0) : 0;
        for (unsigned i=0;i<s->count;i++) {
            unsigned f=s->items[i].format; add_format(r,f);
            if (text(f)) { add_format(r,1); add_format(r,7); add_format(r,13); }
            if (f==8 || f==17) add_format(r,2);
            if (f==2) add_format(r,8);
        } break;
    case DESK_CLIP_REGISTER: {
        if (!w->count || w->count>DESK_CLIP_NAME_MAX || !desk_utf8_valid((const uint8_t *)w->name,w->count) || memchr(w->name,0,w->count)) { error=-EINVAL; break; }
        unsigned i; char name[DESK_CLIP_NAME_MAX+1]; memcpy(name,w->name,w->count); name[w->count]=0;
        for (i=0;i<s->names;i++) if (name_equal(name,s->registered[i])) break;
        if (i==s->names) {
            if (i==DESK_CLIP_NAMES_MAX) { error=-ENOMEM; break; }
            s->registered[i]=malloc(w->count+1); if (!s->registered[i]) { error=-ENOMEM; break; }
            memcpy(s->registered[i],name,w->count+1); s->names++;
        }
        r->format=0xc000+i; break;
    }
    case DESK_CLIP_NAME:
        if (w->format<0xc000 || w->format>=0xc000+s->names) error=-EINVAL;
        else { strcpy(r->name,s->registered[w->format-0xc000]); r->count=strlen(r->name); } break;
    case DESK_CLIP_EMPTY:
        if (s->opener!=client) { error=-EPERM; break; }
        if (w->token && w->token!=s->sequence) { error=-EAGAIN; break; }
        clear(s); s->owner=client; s->token=s->open_token; changed(s); break;
    case DESK_CLIP_PUT:
        if (s->owner!=client || (!(w->flags&(DESK_CLIP_RENDERED|DESK_CLIP_RENDERING)) && s->opener!=client)) error=-EPERM;
        else error=put(s,w,data); break;
    case DESK_CLIP_GET: {
        if (s->opener!=client) { error=-EPERM; break; }
        unsigned f=w->format; struct clip_item *p=item(s,f);
        if (!p && f==2) p=item(s,8);
        if (!p && f==8) p=item(s,2);
        if (!p && (f==8 || f==2)) p=item(s,17);
        if (!p && text(f)) { p=item(s,13); if (!p) p=item(s,1); if (!p) p=item(s,7); }
        if (!p) { error=-ENOENT; break; }
        if (p->delayed && p->declined) { p->declined=0; r->format=p->format; error=-ENOENT; break; }   /* round 6: declined, still listed */
        if (p->delayed) { r->format=p->format; if (p->rendering) r->flags=DESK_CLIP_RENDERING; error=-EAGAIN; break; }
        if (p->format!=f && text(f)) { struct clip_item *locale=item(s,16);
            if (locale && locale->delayed && locale->declined) { locale->declined=0; locale=NULL; }   /* round 6: the system locale */
            if (locale && locale->delayed) { r->format=16; error=-EAGAIN; break; }
            uint32_t lcid=locale ? desk_get32(locale->data) : s->locale;
            if (!clip_text_page(lcid,1) || !clip_text_page(lcid,7)) lcid=s->locale;
            error=synth(p,f,out,&r->bytes,lcid); break; }
        if (p->bytes) { *out=malloc(p->bytes); if (!*out) { error=-ENOMEM; break; } memcpy(*out,p->data,p->bytes); }
        r->bytes=p->bytes; break;
    }
    case DESK_CLIP_CLOSE:
        if (s->opener!=client) { error=-EPERM; break; }
        if (s->owner==client && (item(s,1)||item(s,7)||item(s,13)) && !item(s,16)) {
            unsigned char b[4]; desk_put32(b,s->locale);
            struct desk_clip_wire locale={.format=16,.bytes=4}; error=put(s,&locale,b);
        }
        s->opener=s->open_token=0;
        for (unsigned i=0;i<s->count;i++) s->items[i].declined=0;
        break;
    case DESK_CLIP_RELEASE:
        if (s->owner==client && s->token==w->token) {
            uint32_t opener=s->opener,token=s->open_token;
            clip_disconnect(s,client); s->opener=opener; s->open_token=token;
        }
        break;
    case DESK_CLIP_WATCH: break; /* subscriptions belong to the transport */
    default: error=-EINVAL; break;
    }
    r->sequence=s->sequence; r->token=s->token; r->result=error; return error;
}
static int text_utf8_valid(const unsigned char *s, unsigned n)
{
    for (unsigned i=0;i<n;) {
        unsigned c=s[i++],minimum,extra;
        if (c<128) { if (!c) return 0; continue; }
        if (c>=0xc2 && c<=0xdf) { c&=31; extra=1; minimum=128; }
        else if (c>=0xe0 && c<=0xef) { c&=15; extra=2; minimum=2048; }
        else if (c>=0xf0 && c<=0xf4) { c&=7; extra=3; minimum=65536; }
        else return 0;
        if (extra>n-i) return 0;
        while (extra--) { unsigned b=s[i++]; if ((b&0xc0)!=0x80) return 0; c=(c<<6)|(b&63); }
        if (c<minimum || c>0x10ffff || (c>=0xd800 && c<=0xdfff)) return 0;
    }
    return 1;
}
int clip_text_encode(const char *s, size_t n, void **out, uint32_t *bytes)
{
    if ((!s && n) || n>DESK_CLIP_ITEM_MAX/4-1 || (n && (!text_utf8_valid((const uint8_t *)s,n) || memchr(s,0,n)))) return -EINVAL;
    unsigned char *b=malloc(4*n+2); if (!b) return -ENOMEM;
    unsigned used=0;
    for (size_t i=0;i<n;) {
        unsigned c=(unsigned char)s[i++];
        if (c>=0xc0) { unsigned left=c<0xe0 ? 1 : c<0xf0 ? 2 : 3; c&=(1u<<(6-left))-1; while (left--) c=(c<<6)|((unsigned char)s[i++]&63); }
        if (c=='\n' && (i<2 || s[i-2]!='\r')) { b[used++]='\r'; b[used++]=0; }
        if (c>=0x10000) { unsigned h=0xd800+((c-0x10000)>>10); b[used++]=h; b[used++]=h>>8; c=0xdc00+((c-0x10000)&1023); }
        b[used++]=c; b[used++]=c>>8;
    }
    b[used++]=0; b[used++]=0; *out=b; *bytes=used; return 0;
}
int clip_text_decode(const void *data, uint32_t n, char **out)
{
    const unsigned char *b=data;
    if (!b || n<2 || (n&1) || n>DESK_CLIP_ITEM_MAX || b[n-2] || b[n-1]) return -EINVAL;
    char *s=malloc((size_t)n*2+1); if (!s) return -ENOMEM;
    unsigned used=0;
    for (unsigned i=0;i+1<n;i+=2) {
        unsigned c=b[i]|((unsigned)b[i+1]<<8); if (!c) break;
        if (c=='\r' && i+3<n && b[i+2]=='\n' && !b[i+3]) continue;
        if (c>=0xd800 && c<=0xdbff && i+3<n) { unsigned lo=b[i+2]|((unsigned)b[i+3]<<8); if (lo>=0xdc00 && lo<=0xdfff) { c=0x10000+((c-0xd800)<<10)+(lo-0xdc00); i+=2; } else c=0xfffd; }
        else if (c>=0xd800 && c<=0xdfff) c=0xfffd;
        if (c<128) s[used++]=c;
        else { if (c>=0x10000) s[used++]=0xf0|(c>>18); else if (c>=2048) s[used++]=0xe0|(c>>12); else s[used++]=0xc0|(c>>6);
            if (c>=0x10000) s[used++]=0x80|((c>>12)&63);
            if (c>=2048) s[used++]=0x80|((c>>6)&63);
            s[used++]=0x80|(c&63); }
    }
    s[used]=0; *out=s; return 0;
}
int clip_text_decode_ansi(const void *data,uint32_t n,char **out)
{
    if(!data || !n || n>DESK_CLIP_ITEM_MAX || ((const unsigned char *)data)[n-1])return -EINVAL;
    struct clip_item source={.format=1,.bytes=n,.data=(unsigned char *)data};
    /* CLP ANSI names are Windows-1252 (fx-bc-pr); w32a's synth takes an LCID. */
    void *wide=NULL;uint32_t bytes=0;int e=synth(&source,13,&wide,&bytes,0x409);
    if(!e)e=clip_text_decode(wide,bytes,out);
    free(wide);return e;
}
int clip_dib_encode(const uint32_t *pixels, unsigned stride, unsigned w, unsigned h, void **out, uint32_t *bytes)
{
    if (!pixels || !w || !h || w>2048 || h>2048 || stride<w) return -EINVAL;
    unsigned pitch=(w*3+3)&~3u, n=40+pitch*h;
    if (n>DESK_CLIP_ITEM_MAX) return -ENOMEM;
    unsigned char *b=calloc(1,n); if (!b) return -ENOMEM;
    desk_put32(b,40); desk_put32(b+4,w); desk_put32(b+8,h); b[12]=1; b[14]=24; desk_put32(b+20,pitch*h);
    for (unsigned y=0;y<h;y++) for (unsigned x=0;x<w;x++) { unsigned c=pixels[(h-1-y)*stride+x], k=40+y*pitch+3*x; b[k]=c; b[k+1]=c>>8; b[k+2]=c>>16; }
    *out=b; *bytes=n; return 0;
}
int clip_dib_decode(const void *data, uint32_t n, uint32_t **out, unsigned *width, unsigned *height)
{
    struct dib_layout d;
    const uint8_t *b = data;
    if (!out || !width || !height || !dib_layout_read(data,n,0,&d) ||
        d.width>2048 || d.height>2048 || !dib_pixels_valid(&d,b+d.offset,n-d.offset)) return -EINVAL;
    uint8_t *unpacked = NULL;
    const uint8_t *bits = b+d.offset;
    if (d.compression==1 || d.compression==2) {
        unpacked=malloc(d.size); if (!unpacked) return -ENOMEM;
        if (!dib_rle(&d,bits,n-d.offset,unpacked)) { free(unpacked); return -EINVAL; }
        bits=unpacked;
    }
    uint32_t *pixels=malloc(d.width*d.height*4);
    if (!pixels) { free(unpacked); return -ENOMEM; }
    for (unsigned y=0;y<d.height;y++) for (unsigned x=0;x<d.width;x++) {
        const uint8_t *row=bits+(d.top_down ? y : d.height-1-y)*d.pitch;
        pixels[y*d.width+x]=dib_rgb(b,&d,row,x);
    }
    free(unpacked);
    *out=pixels; *width=d.width; *height=d.height; return 0;
}
