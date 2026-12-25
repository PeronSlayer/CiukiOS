/* Cabinet envelope authored for the bounded Point and Print media path.
 * Compression: existing zlib 1.3.1 and pinned libmspack LZX, unmodified.
 * Cabinet sets follow [MS-CAB] 2.3-2.5 (linked CFHEADER strings, continued
 * CFFILE folder indices and CFDATA blocks with cbUncomp==0); the merge rules
 * match libmspack cabd.c. References/limits: printing-point-and-print.md.
 * SPDX-License-Identifier: MIT */
#include "pointprint_cab.h"
#include "../../sdk/libzip/zlib.h"
#include "../../sdk/win32/lz32/mspack/mspack.h"
#include "../../sdk/win32/lz32/mspack/lzx.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>

#define FRAME 32768u
#define COMPRESSED (FRAME + 6144u)
struct input {
    const uint8_t *bytes;
    uint32_t size;
    void *ctx;
    int (*poll)(void *);
};
struct segment { unsigned image; uint32_t start, end, blocks; };
struct folder { uint8_t *bytes; uint32_t size, packed, type; unsigned first, segments; };
struct member { char name[PP_PATH]; uint32_t size, offset, folder; unsigned fidx; };
struct image { const struct input *in; unsigned flags, folder_reserve, data_reserve; uint32_t table_end; };
struct pp_cab {
    unsigned folders, files, segments, images;
    uint32_t work;
    struct folder folder[PP_FILES];
    struct member file[PP_FILES], pending[PP_FILES];
    struct segment segment[PP_FILES+PP_CAB_SET];
    struct image image[PP_CAB_SET];
};
static uint32_t u16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1]<<8; }
static uint32_t u32(const uint8_t *p) { return u16(p) | u16(p+2)<<16; }
static int check(const struct input *s)
{ int e=s->poll(s->ctx); return e>0 ? -EPROTO : e; }
static int range(const struct input *s, uint32_t at, uint32_t n)
{ return at<=s->size && n<=s->size-at; }
static uint32_t checksum(const uint8_t *p, uint32_t n, uint32_t sum)
{
    while (n>=4) { sum^=u32(p); p+=4; n-=4; }
    uint32_t tail=0; while (n--) tail=(tail<<8)|*p++;
    return sum^tail;
}
/* Canonicalize every archive name, including unrequested entries. No basename
 * stripping: two directories containing the same basename remain distinct. */
static int filename(const uint8_t *p, uint32_t n, char out[PP_PATH])
{
    if (!n || n>=PP_PATH) return -EINVAL;
    uint32_t start=0;
    for (uint32_t i=0;i<=n;i++) {
        if (i<n && p[i]!='\\') {
            if (p[i]>=127) return -EOPNOTSUPP;
            if (p[i]<32 || p[i]=='/' || p[i]==':') return -EINVAL;
            continue;
        }
        uint32_t len=i-start; char part[PP_NAME], normalized[PP_NAME];
        if (!len || len>=PP_NAME) return -EINVAL;
        memcpy(part,p+start,len); part[len]=0;
        int e=pp_filename(part,normalized); if (e) return e;
        memcpy(out+start,normalized,len);
        if (i<n) out[i]='\\';
        start=i+1;
    }
    out[n]=0; return 0;
}
static int block(const struct input *s, uint32_t *at, unsigned reserve,
                 const uint8_t **payload, uint32_t *compressed, uint32_t *expanded)
{
    int e=check(s); if (e) return e;
    if (!range(s,*at,8u+reserve)) return -EPROTO;
    const uint8_t *h=s->bytes+*at;
    uint32_t n=u16(h+4), bytes=u16(h+6);
    if (bytes>FRAME || !n || n>COMPRESSED || !range(s,*at+8u+reserve,n)) return -EPROTO;
    *payload=h+8u+reserve; *compressed=n; *expanded=bytes;
    uint32_t sum=u32(h);
    if (sum && checksum(h+4,4,checksum(*payload,n,0))!=sum) return -EPROTO;
    *at+=8u+reserve+n; return 0;
}
static int mszip(const struct input *s, const uint8_t *in, uint32_t bytes,
                  uint8_t *out, uint32_t expanded, const uint8_t *dictionary, unsigned history)
{
    if (bytes<3 || in[0]!='C' || in[1]!='K') return -EPROTO;
    z_stream z; memset(&z,0,sizeof(z));
    int r=inflateInit2(&z,-15); if (r!=Z_OK) return r==Z_MEM_ERROR ? -ENOMEM : -EPROTO;
    if (history) r=inflateSetDictionary(&z,dictionary,history);
    z.next_in=(Bytef *)in+2; z.avail_in=bytes-2;
    z.next_out=out; z.avail_out=expanded;
    if (r==Z_OK) r=inflate(&z,Z_FINISH);
    int e=r==Z_MEM_ERROR ? -ENOMEM : r!=Z_STREAM_END || z.avail_in || z.total_out!=expanded ? -EPROTO : 0;
    if (inflateEnd(&z)!=Z_OK && !e) e=-EPROTO;
    int polled=check(s); return polled ? polled : e;
}
struct lzx_memory {
    struct mspack_system sys;
    const struct input *source;
    const uint8_t *in;
    uint8_t *out;
    uint32_t in_size, in_pos, out_size, out_pos;
    int error;
};
static int lzx_read(struct mspack_file *f, void *out, int count)
{
    struct lzx_memory *m=(void *)f; m->error=check(m->source);
    if (m->error || count<0) return -1;
    uint32_t n=(unsigned)count; if (n>m->in_size-m->in_pos) n=m->in_size-m->in_pos;
    memcpy(out,m->in+m->in_pos,n); m->in_pos+=n; return (int)n;
}
static int lzx_write(struct mspack_file *f, void *in, int count)
{
    struct lzx_memory *m=(void *)f; m->error=check(m->source);
    if (m->error || count<0 || (unsigned)count>m->out_size-m->out_pos) return -1;
    memcpy(m->out+m->out_pos,in,(unsigned)count); m->out_pos+=(unsigned)count; return count;
}
static void *lzx_alloc(struct mspack_system *s, size_t n)
{ (void)s; return n<=PP_PACKAGE_BYTES ? malloc(n) : NULL; }
static void lzx_copy(void *src, void *dst, size_t n) { memcpy(dst,src,n); }
static void lzx_message(struct mspack_file *f, const char *fmt, ...) { (void)f; (void)fmt; }
static int lzx(const struct input *s, unsigned window, const uint8_t *p, uint32_t n,
                 uint8_t *out, uint32_t bytes)
{
    struct lzx_memory *m=calloc(1,sizeof(*m)); if (!m) return -ENOMEM;
    m->source=s; m->in=p; m->in_size=n; m->out=out; m->out_size=bytes;
    m->sys.read=lzx_read; m->sys.write=lzx_write; m->sys.alloc=lzx_alloc;
    m->sys.free=free; m->sys.copy=lzx_copy; m->sys.message=lzx_message;
    struct mspack_file *file=(void *)m;
    struct lzxd_stream *z=lzxd_init(&m->sys,file,file,(int)window,0,4096,bytes,0);
    if (!z) { free(m); return -ENOMEM; }
    int r=lzxd_decompress(z,bytes);
    int e=m->error ? m->error : r!=MSPACK_ERR_OK || m->out_pos!=bytes ? -EPROTO : 0;
    lzxd_free(z); free(m);
    int polled=check(s); return polled ? polled : e;
}
struct header {
    uint32_t file_at, table_at;
    unsigned flags, folders, files, folder_reserve, data_reserve, set_id, index;
    char prev[PP_NAME], next[PP_NAME], prev_disk[256], next_disk[256];
};
/* One NUL-terminated CFHEADER link string: at most 255 printable ASCII bytes.
 * Cabinet names are canonical plain names (never paths); labels are text. */
static int cstring(const struct input *s, uint32_t *at, char *out, size_t cap, int cabinet)
{
    if (*at>=s->size) return -EPROTO;
    const uint8_t *end=memchr(s->bytes+*at,0,s->size-*at); if (!end) return -EPROTO;
    uint32_t n=(uint32_t)(end-(s->bytes+*at)); if (n>255) return -EPROTO;
    const uint8_t *p=s->bytes+*at; *at+=n+1;
    for (uint32_t i=0;i<n;i++) if (p[i]<32 || p[i]>=127) return -EINVAL;
    if (cabinet) {
        if (!n || n>=PP_NAME) return -EINVAL;
        for (uint32_t i=0;i<n;i++) if (p[i]=='\\' || p[i]=='/' || p[i]==':') return -EINVAL;
        char part[PP_NAME]; memcpy(part,p,n); part[n]=0;
        return pp_filename(part,out);
    }
    if (n>=cap) return -EPROTO;
    memcpy(out,p,n); out[n]=0; return 0;
}
static int header(const struct input *s, struct header *h)
{
    memset(h,0,sizeof(*h));
    const uint8_t *p=s->bytes; uint32_t bytes=s->size;
    if (bytes>PP_FILE_BYTES) return -EFBIG;
    if (bytes<36) return -EPROTO;
    if (memcmp(p,"MSCF",4) || u32(p+4) || u32(p+8)!=bytes || u32(p+12) || u32(p+20)) return -EPROTO;
    if (p[24]!=3 || p[25]!=1 || (u16(p+30)&~7u)) return -EOPNOTSUPP;
    h->flags=u16(p+30); h->set_id=u16(p+32); h->index=u16(p+34);
    h->folders=u16(p+26); h->files=u16(p+28); h->file_at=u32(p+16);
    if (!h->folders || !h->files) return -EPROTO;
    if (h->folders>PP_FILES || h->files>PP_FILES) return -E2BIG;
    uint32_t at=36;
    if (h->flags&4u) {
        if (!range(s,at,4)) return -EPROTO;
        h->folder_reserve=p[at+2]; h->data_reserve=p[at+3];
        unsigned reserve=u16(p+at); at+=4;
        if (!range(s,at,reserve)) return -EPROTO;
        at+=reserve;
    }
    int e=0;
    if (h->flags&1u) {
        e=cstring(s,&at,h->prev,sizeof(h->prev),1);
        if (!e) e=cstring(s,&at,h->prev_disk,sizeof(h->prev_disk),0);
    }
    if (!e && (h->flags&2u)) {
        e=cstring(s,&at,h->next,sizeof(h->next),1);
        if (!e) e=cstring(s,&at,h->next_disk,sizeof(h->next_disk),0);
    }
    if (e) return e;
    if (!range(s,at,h->folders*(8u+h->folder_reserve))) return -EPROTO;
    h->table_at=at; return 0;
}
int pp_cab_link(const void *data, uint32_t bytes, struct pp_cab_link *out)
{
    if (!out) return -EINVAL; memset(out,0,sizeof(*out));
    if (!data) return -EINVAL;
    struct input s={data,bytes,NULL,NULL}; struct header h; int e=header(&s,&h); if (e) return e;
    out->flags=h.flags&3u; out->set_id=(uint16_t)h.set_id; out->index=(uint16_t)h.index;
    memcpy(out->prev,h.prev,sizeof(out->prev)); memcpy(out->next,h.next,sizeof(out->next));
    memcpy(out->prev_disk,h.prev_disk,sizeof(out->prev_disk));
    memcpy(out->next_disk,h.next_disk,sizeof(out->next_disk));
    return 0;
}
/* Walks one segment's CFDATA headers: 1 if its final block continues in the
 * next cabinet (cbUncomp==0), 0 if complete. */
static int split_tail(const struct input *s, const struct segment *g, unsigned reserve)
{
    uint32_t at=g->start; int split=0;
    for (uint32_t j=0;j<g->blocks;j++) {
        int e=check(s); if (e) return e;
        if (!range(s,at,8u+reserve)) return -EPROTO;
        const uint8_t *h=s->bytes+at; uint32_t n=u16(h+4);
        if (!n || n>COMPRESSED || !range(s,at+8u+reserve,n)) return -EPROTO;
        split=!u16(h+6); at+=8u+reserve+n;
    }
    return split;
}
struct scratch {
    struct header h;
    unsigned prev[PP_FILES], next[PP_FILES], prior[PP_FILES];
    unsigned prev_n, next_n, prior_n;
    int prior_split;
    unsigned set_id;
};
static int find_member(const struct pp_cab *c, const char *name)
{
    for (unsigned i=0;i<c->files;i++) if (!strcmp(c->file[i].name,name)) return (int)i;
    return -1;
}
/* Append one cabinet of the set: members (continued entries must repeat the
 * earlier entry exactly), then folders (the first folder merges with the last
 * of the previous cabinet when a member or a split CFDATA block crosses). */
static int add_image(struct pp_cab *c, struct scratch *t, unsigned k, unsigned count, const struct input *s)
{
    struct header *h=&t->h; int e=header(s,h); if (e) return e;
    int single=count==1; int bad=single ? -EOPNOTSUPP : -EPROTO;
    if (single) { if ((h->flags&3u) || h->index) return -EOPNOTSUPP; }
    else {
        if (!!(h->flags&1u)!=(k>0) || !!(h->flags&2u)!=(k+1<count)) return -EPROTO;
        if (h->index!=k) return -EPROTO;
        if (!k) t->set_id=h->set_id; else if (h->set_id!=t->set_id) return -EPROTO;
    }
    struct image *im=&c->image[k]; im->in=s; im->flags=h->flags;
    im->folder_reserve=h->folder_reserve; im->data_reserve=h->data_reserve;
    uint32_t at=h->file_at; const uint8_t *p=s->bytes;
    if (at<h->table_at+h->folders*(8u+h->folder_reserve) || !range(s,at,0)) return -EPROTO;
    for (unsigned i=0;i<h->files;i++) {
        e=check(s); if (e) return e;
        if (!range(s,at,16)) return -EPROTO;
        struct member *f=&c->pending[i];
        f->size=u32(p+at); f->offset=u32(p+at+4); f->fidx=u16(p+at+8);
        if (u16(p+at+14)&~0x27u) return -EOPNOTSUPP;
        if (f->fidx>=0xfffdu) {
            unsigned need=f->fidx==0xfffdu ? 1u : f->fidx==0xfffeu ? 2u : 3u;
            if ((h->flags&need)!=need || (f->fidx==0xffffu && h->folders!=1)) return bad;
        } else if (f->fidx>=h->folders) return -EPROTO;
        if (f->size>PP_FILE_BYTES) return -EFBIG;
        at+=16; const uint8_t *end=memchr(p+at,0,s->size-at);
        if (!end) return -EPROTO;
        e=filename(p+at,(uint32_t)(end-p-at),f->name); if (e) return e;
        at=(uint32_t)(end-p)+1;
        for (unsigned j=0;j<i;j++) if (!strcmp(f->name,c->pending[j].name)) return -EEXIST;
    }
    im->table_end=at;
    t->prev_n=t->next_n=0;
    for (unsigned i=0;i<h->files;i++) {
        const struct member *f=&c->pending[i]; int old=find_member(c,f->name);
        int resumed=f->fidx==0xfffdu || f->fidx==0xffffu;
        if (!resumed) { if (old>=0) return -EEXIST; continue; }
        if (old<0 || c->file[old].size!=f->size || c->file[old].offset!=f->offset) return -EPROTO;
        t->prev[t->prev_n++]=(unsigned)old;
    }
    int merge=k && (t->prev_n || t->prior_n || t->prior_split);
    if (k && (t->prev_n!=t->prior_n || memcmp(t->prev,t->prior,t->prev_n*sizeof(t->prev[0])))) return -EPROTO;
    if (!k && t->prev_n) return -EPROTO;
    unsigned base=merge ? c->folders-1 : c->folders;
    for (unsigned i=0;i<h->folders;i++) {
        const uint8_t *q=p+h->table_at+i*(8u+h->folder_reserve);
        uint32_t start=u32(q), type=u16(q+6); unsigned blocks=u16(q+4);
        unsigned kind=type&15, window=type>>8;
        if (kind==3 ? (type&0xf0) || window<15 || window>21 : type>1) return -EOPNOTSUPP;
        if (start<im->table_end || !range(s,start,0)) return -EPROTO;
        if (c->segments>=PP_FILES+PP_CAB_SET) return -E2BIG;
        struct folder *f;
        if (!i && merge) {
            f=&c->folder[c->folders-1]; if (f->type!=type) return -EPROTO;
            f->segments++;
        } else {
            if (c->folders>=PP_FILES) return -E2BIG;
            f=&c->folder[c->folders++]; f->type=type; f->first=c->segments; f->segments=1;
        }
        c->segment[c->segments++]=(struct segment){k,start,start,blocks};
    }
    for (unsigned i=0;i<h->files;i++) {
        struct member *f=&c->pending[i];
        if (f->fidx==0xfffdu || f->fidx==0xffffu) {
            unsigned idx=t->prev[0]; unsigned seen=0;
            for (unsigned j=0;j<t->prev_n;j++) if (!strcmp(c->file[t->prev[j]].name,f->name)) { idx=t->prev[j]; seen=1; }
            if (!seen || c->file[idx].folder!=base) return -EPROTO;
            if (f->fidx==0xffffu) t->next[t->next_n++]=idx;
            continue;
        }
        if (c->files>=PP_FILES) return -E2BIG;
        struct member *m=&c->file[c->files]; memcpy(m,f,sizeof(*m));
        m->folder=f->fidx==0xfffeu ? c->folders-1 : base+f->fidx;
        if (f->fidx==0xfffeu) t->next[t->next_n++]=c->files;
        c->files++;
    }
    int split=split_tail(s,&c->segment[c->segments-1],h->data_reserve);
    if (split<0) return split;
    if (split && !(h->flags&2u)) return bad; /* lone cabinet: continued CFDATA is unsupported */
    t->prior_n=t->next_n; t->prior_split=split;
    memcpy(t->prior,t->next,t->next_n*sizeof(t->next[0]));
    c->images=k+1; return 0;
}
struct cursor { struct pp_cab *c; const struct folder *f; unsigned seg, block; uint32_t at; uint8_t *join; };
static void cursor_start(struct cursor *r, struct pp_cab *c, const struct folder *f, uint8_t *join)
{ r->c=c; r->f=f; r->seg=r->block=0; r->at=f->segments ? c->segment[f->first].start : 0; r->join=join; }
/* Next logical CFDATA block of a (possibly merged) folder: 0 block, 1 folder
 * end, <0 error. A piece with cbUncomp==0 is joined with the first block of
 * the next cabinet's segment and may only end a segment. */
static int cursor_next(struct cursor *r, const uint8_t **payload, uint32_t *n, uint32_t *bytes)
{
    uint32_t joined=0;
    for (;;) {
        while (r->seg<r->f->segments && r->block==r->c->segment[r->f->first+r->seg].blocks) {
            r->seg++; r->block=0;
            if (r->seg<r->f->segments) {
                const struct segment *next=&r->c->segment[r->f->first+r->seg];
                r->at=next->start; if (joined && !next->blocks) return -EPROTO;
            }
        }
        if (r->seg==r->f->segments) return joined ? -EPROTO : 1;
        struct segment *g=&r->c->segment[r->f->first+r->seg]; const struct image *im=&r->c->image[g->image];
        const uint8_t *piece; uint32_t pn, pb;
        int e=block(im->in,&r->at,im->data_reserve,&piece,&pn,&pb); if (e) return e;
        if (++r->block==g->blocks) g->end=r->at;
        if (!pb) {
            if (r->c->images==1) return -EOPNOTSUPP; /* continued CFDATA of a lone cabinet */
            if (r->block!=g->blocks || r->seg+1>=r->f->segments || joined+pn>COMPRESSED) return -EPROTO;
            memcpy(r->join+joined,piece,pn); joined+=pn; continue;
        }
        if (joined) {
            if (joined+pn>COMPRESSED) return -EPROTO;
            memcpy(r->join+joined,piece,pn); *payload=r->join; *n=joined+pn;
        } else { *payload=piece; *n=pn; }
        *bytes=pb; return 0;
    }
}
static int folders(struct pp_cab *c, uint32_t limit)
{
    const struct input *s=c->image[0].in; uint32_t aggregate=0;
    uint8_t *join=malloc(COMPRESSED); if (!join) return -ENOMEM;
    int e=0;
    for (unsigned i=0;!e && i<c->folders;i++) {
        struct folder *f=&c->folder[i]; struct cursor r; cursor_start(&r,c,f,join);
        uint32_t total=0, packed=0; int short_block=0;
        for (;;) {
            const uint8_t *p; uint32_t n, bytes; int next=cursor_next(&r,&p,&n,&bytes);
            if (next) { e=next<0 ? next : 0; break; }
            if (short_block) { e=-EOPNOTSUPP; break; }
            if ((f->type&15)==0 && n!=bytes) { e=-EPROTO; break; }
            if ((f->type&15)==3 && bytes!=FRAME) short_block=1;
            if (bytes>PP_PACKAGE_BYTES-total || n>PP_FILE_BYTES-packed) { e=-EFBIG; break; }
            total+=bytes; packed+=n;
        }
        if (!e && total>limit-aggregate) e=-EFBIG;
        if (e) break;
        aggregate+=total; f->size=total; f->packed=packed;
    }
    for (unsigned i=0;!e && i<c->segments;i++)
        for (unsigned j=0;!e && j<i;j++)
            if (c->segment[i].image==c->segment[j].image && c->segment[i].start<c->segment[j].end &&
                c->segment[j].start<c->segment[i].end) e=-EPROTO;
    if (e) { free(join); return e; }
    c->work=aggregate;
    for (unsigned i=0;!e && i<c->files;i++) {
        struct member *f=&c->file[i];
        if (f->offset>c->folder[f->folder].size || f->size>c->folder[f->folder].size-f->offset) e=-EPROTO;
        for (unsigned j=0;!e && j<i;j++) {
            const struct member *other=&c->file[j];
            if (f->folder==other->folder && f->size && other->size &&
                f->offset<other->offset+other->size && other->offset<f->offset+f->size) e=-EPROTO;
        }
    }
    for (unsigned i=0;!e && i<c->folders;i++) {
        struct folder *f=&c->folder[i];
        f->bytes=malloc(f->size ? f->size : 1); if (!f->bytes) { e=-ENOMEM; break; }
        if (!f->size) continue;
        uint8_t *packed=(f->type&15)==3 ? malloc(f->packed) : NULL;
        if ((f->type&15)==3 && !packed) { e=-ENOMEM; break; }
        struct cursor r; cursor_start(&r,c,f,join); uint32_t done=0, used=0;
        for (;;) {
            const uint8_t *p; uint32_t n, bytes; int next=cursor_next(&r,&p,&n,&bytes);
            if (next) { e=next<0 ? next : 0; break; }
            switch (f->type&15) {
            case 0: memcpy(f->bytes+done,p,bytes); break;
            case 1: {
                unsigned history=done>FRAME ? FRAME : done;
                e=mszip(s,p,n,f->bytes+done,bytes,f->bytes+done-history,history); break;
            }
            case 3: memcpy(packed+used,p,n); used+=n; break;
            }
            if (e) break;
            done+=bytes;
        }
        if (!e && packed) e=lzx(s,f->type>>8,packed,used,f->bytes,f->size);
        free(packed);
    }
    free(join);
    return e ? e : check(s);
}
void pp_cab_close(struct pp_cab *c)
{ if (c) { for (unsigned i=0;i<c->folders;i++) free(c->folder[i].bytes); free(c); } }
uint32_t pp_cab_work(const struct pp_cab *c) { return c ? c->work : 0; }
int pp_cab_open(const void *data, uint32_t bytes, void *ctx, int (*poll)(void *), struct pp_cab **out)
{ return pp_cab_open_limit(data,bytes,PP_PACKAGE_BYTES,ctx,poll,out); }
int pp_cab_open_limit(const void *data, uint32_t bytes, uint32_t limit,
                       void *ctx, int (*poll)(void *), struct pp_cab **out)
{
    const struct pp_cab_part part={data,bytes};
    return pp_cab_open_set(&part,1,limit,ctx,poll,out);
}
int pp_cab_open_set(const struct pp_cab_part *part, unsigned count, uint32_t limit,
                    void *ctx, int (*poll)(void *), struct pp_cab **out)
{
    if (!out) return -EINVAL; *out=NULL;
    if (!part || !count || !poll) return -EINVAL;
    if (count>PP_CAB_SET) return -E2BIG;
    if (limit>PP_PACKAGE_BYTES) return -EINVAL;
    for (unsigned i=0;i<count;i++) {
        if (!part[i].data) return -EINVAL;
        if (part[i].bytes>PP_FILE_BYTES) return -EFBIG;
    }
    struct input in[PP_CAB_SET]; int e;
    for (unsigned i=0;i<count;i++) in[i]=(struct input){part[i].data,part[i].bytes,ctx,poll};
    e=check(&in[0]); if (e) return e;
    struct pp_cab *c=calloc(1,sizeof(*c)); if (!c) return -ENOMEM;
    struct scratch *t=calloc(1,sizeof(*t)); if (!t) { free(c); return -ENOMEM; }
    for (unsigned i=0;!e && i<count;i++) e=add_image(c,t,i,count,&in[i]);
    free(t);
    if (!e) e=folders(c,limit);
    if (e) pp_cab_close(c); else *out=c;
    return e;
}
static const struct member *find(const struct pp_cab *c, const char *name)
{
    if (!c || !name) return NULL;
    for (unsigned i=0;i<c->files;i++) if (!strcmp(c->file[i].name,name)) return &c->file[i];
    return NULL;
}
int pp_cab_size(const struct pp_cab *c, const char *name, uint32_t *out)
{
    if (!out) return -EINVAL; *out=0;
    const struct member *f=find(c,name); if (!f) return -ENOENT;
    *out=f->size; return 0;
}
int pp_cab_read(const struct pp_cab *c, const char *name, uint32_t offset, void *out, unsigned n)
{
    if (!out && n) return -EINVAL;
    const struct member *f=find(c,name); if (!f) return -ENOENT;
    if (offset>f->size) return -EINVAL;
    if (n>f->size-offset) n=f->size-offset;
    if (n) memcpy(out,c->folder[f->folder].bytes+f->offset+offset,n);
    return (int)n;
}
