/* Cabinet envelope authored for the bounded Point and Print media path.
 * Compression: existing zlib 1.3.1 and pinned libmspack LZX, unmodified.
 * References/limits: printing-point-and-print.md, source cabinets.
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
struct folder { uint8_t *bytes; uint32_t size, packed, start, end, blocks, type; };
struct member { char name[PP_PATH]; uint32_t size, offset, folder; };
struct pp_cab {
    unsigned folders, files;
    uint32_t work;
    struct folder folder[PP_FILES];
    struct member file[PP_FILES];
};
struct input {
    const uint8_t *bytes;
    uint32_t size;
    void *ctx;
    int (*poll)(void *);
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
    if (!bytes) return -EOPNOTSUPP; /* continued CFDATA */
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
static int folders(const struct input *s, struct pp_cab *c, unsigned reserve, uint32_t table_end, uint32_t limit)
{
    uint32_t aggregate=0;
    for (unsigned i=0;i<c->folders;i++) {
        struct folder *f=&c->folder[i]; uint32_t at=f->start, total=0, packed=0;
        if (at<table_end || !range(s,at,0)) return -EPROTO;
        for (uint32_t j=0;j<f->blocks;j++) {
            const uint8_t *p; uint32_t n, bytes; int e=block(s,&at,reserve,&p,&n,&bytes); if (e) return e;
            if ((f->type&15)==0 && n!=bytes) return -EPROTO;
            if ((f->type&15)==3 && j+1<f->blocks && bytes!=FRAME) return -EOPNOTSUPP;
            if (bytes>PP_PACKAGE_BYTES-total || n>PP_FILE_BYTES-packed) return -EFBIG;
            total+=bytes; packed+=n;
        }
        if (total>limit-aggregate) return -EFBIG;
        aggregate+=total; f->size=total; f->packed=packed; f->end=at;
        for (unsigned j=0;j<i;j++)
            if (f->start<c->folder[j].end && c->folder[j].start<f->end) return -EPROTO;
    }
    c->work=aggregate;
    for (unsigned i=0;i<c->files;i++) {
        struct member *f=&c->file[i];
        if (f->offset>c->folder[f->folder].size || f->size>c->folder[f->folder].size-f->offset) return -EPROTO;
        for (unsigned j=0;j<i;j++) {
            const struct member *other=&c->file[j];
            if (f->folder==other->folder && f->size && other->size &&
                f->offset<other->offset+other->size && other->offset<f->offset+f->size) return -EPROTO;
        }
    }
    for (unsigned i=0;i<c->folders;i++) {
        struct folder *f=&c->folder[i];
        f->bytes=malloc(f->size ? f->size : 1); if (!f->bytes) return -ENOMEM;
        if (!f->size) continue;
        uint8_t *packed=(f->type&15)==3 ? malloc(f->packed) : NULL;
        if ((f->type&15)==3 && !packed) return -ENOMEM;
        uint32_t at=f->start, done=0, used=0; int e=0;
        for (uint32_t j=0;!e && j<f->blocks;j++) {
            const uint8_t *p; uint32_t n, bytes; e=block(s,&at,reserve,&p,&n,&bytes); if (e) break;
            switch (f->type&15) {
            case 0: memcpy(f->bytes+done,p,bytes); break;
            case 1: {
                unsigned history=done>FRAME ? FRAME : done;
                e=mszip(s,p,n,f->bytes+done,bytes,f->bytes+done-history,history); break;
            }
            case 3: memcpy(packed+used,p,n); used+=n; break;
            }
            done+=bytes;
        }
        if (!e && packed) e=lzx(s,f->type>>8,packed,used,f->bytes,f->size);
        free(packed); if (e) return e;
    }
    return check(s);
}
void pp_cab_close(struct pp_cab *c)
{ if (c) { for (unsigned i=0;i<c->folders;i++) free(c->folder[i].bytes); free(c); } }
uint32_t pp_cab_work(const struct pp_cab *c) { return c ? c->work : 0; }
int pp_cab_open(const void *data, uint32_t bytes, void *ctx, int (*poll)(void *), struct pp_cab **out)
{ return pp_cab_open_limit(data,bytes,PP_PACKAGE_BYTES,ctx,poll,out); }
int pp_cab_open_limit(const void *data, uint32_t bytes, uint32_t limit,
                       void *ctx, int (*poll)(void *), struct pp_cab **out)
{
    if (!out) return -EINVAL; *out=NULL;
    if (!data || !poll) return -EINVAL;
    if (limit>PP_PACKAGE_BYTES) return -EINVAL;
    if (bytes>PP_FILE_BYTES) return -EFBIG;
    struct input s={data,bytes,ctx,poll}; int e=check(&s); if (e) return e;
    if (bytes<36) return -EPROTO;
    const uint8_t *p=data;
    if (memcmp(p,"MSCF",4) || u32(p+4) || u32(p+8)!=bytes || u32(p+12) || u32(p+20)) return -EPROTO;
    if (p[24]!=3 || p[25]!=1 || (u16(p+30)&~7u)) return -EOPNOTSUPP;
    if ((u16(p+30)&3u) || u16(p+34)) return -EOPNOTSUPP;
    unsigned nf=u16(p+26), nc=u16(p+28);
    if (!nf || !nc) return -EPROTO;
    if (nf>PP_FILES || nc>PP_FILES) return -E2BIG;
    struct pp_cab *c=calloc(1,sizeof(*c)); if (!c) return -ENOMEM;
    c->folders=nf; c->files=nc;
    uint32_t at=36, file_at=u32(p+16); unsigned folder_reserve=0, data_reserve=0;
    if (u16(p+30)&4u) {
        if (!range(&s,at,4)) e=-EPROTO;
        else {
            folder_reserve=p[at+2]; data_reserve=p[at+3];
            unsigned reserve=u16(p+at); at+=4;
            if (!range(&s,at,reserve)) e=-EPROTO; else at+=reserve;
        }
    }
    if (!e && !range(&s,at,nf*(8u+folder_reserve))) e=-EPROTO;
    for (unsigned i=0;!e && i<nf;i++,at+=8u+folder_reserve) {
        struct folder *f=&c->folder[i];
        f->start=u32(p+at); f->blocks=u16(p+at+4); f->type=u16(p+at+6);
        unsigned kind=f->type&15, window=f->type>>8;
        if (kind==3 ? (f->type&0xf0) || window<15 || window>21 : f->type>1) e=-EOPNOTSUPP;
    }
    if (!e && (file_at<at || !range(&s,file_at,0))) e=-EPROTO;
    at=file_at;
    for (unsigned i=0;!e && i<nc;i++) {
        e=check(&s); if (e) break;
        if (!range(&s,at,16)) { e=-EPROTO; break; }
        struct member *f=&c->file[i];
        f->size=u32(p+at); f->offset=u32(p+at+4); f->folder=u16(p+at+8);
        if (u16(p+at+14)&~0x27u) { e=-EOPNOTSUPP; break; }
        if (f->folder>=0xfffdu) { e=-EOPNOTSUPP; break; }
        if (f->folder>=nf) { e=-EPROTO; break; }
        if (f->size>PP_FILE_BYTES) { e=-EFBIG; break; }
        at+=16; const uint8_t *end=memchr(p+at,0,bytes-at);
        if (!end) { e=-EPROTO; break; }
        e=filename(p+at,(uint32_t)(end-p-at),f->name); at=(uint32_t)(end-p)+1;
        for (unsigned j=0;!e && j<i;j++) if (!strcmp(f->name,c->file[j].name)) e=-EEXIST;
    }
    if (!e) e=folders(&s,c,data_reserve,at,limit);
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
