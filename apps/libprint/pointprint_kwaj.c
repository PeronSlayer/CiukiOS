/* Memory-only libmspack system for one KWAJ expansion. Format and decoder:
 * sdk/win32/lz32/mspack (libmspack pinned in UPSTREAM.json), LGPL-2.1.
 * SPDX-License-Identifier: MIT */
#include "pointprint_kwaj.h"
#include <mspack.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>

struct memory {
    const uint8_t *input;
    uint8_t *output;
    uint32_t size, position, capacity, limit;
    int writing;
    struct kwaj *owner;
};
struct kwaj {
    struct mspack_system system; /* first: callbacks recover this from the system or file */
    struct memory input, output;
    void *ctx;
    int (*poll)(void *);
    int error, over;
};
struct mspack_system *mspack_default_system;
int mspack_valid_system(struct mspack_system *s)
{ return s && s->open && s->close && s->read && s->write && s->seek && s->tell && s->alloc && s->free && s->copy; }
static struct mspack_file *open_memory(struct mspack_system *s, const char *name, int mode)
{
    (void)name; struct kwaj *k=(struct kwaj *)s;
    struct memory *m=mode==MSPACK_SYS_OPEN_READ ? &k->input : &k->output;
    if (mode!=MSPACK_SYS_OPEN_READ && mode!=MSPACK_SYS_OPEN_WRITE) return NULL;
    m->position=0; return (struct mspack_file *)m;
}
static void close_memory(struct mspack_file *f) { (void)f; }
static int check(struct kwaj *k)
{
    if (k->error) return -1;
    int e=k->poll(k->ctx); if (e) { k->error=e>0 ? -EPROTO : e; return -1; }
    return 0;
}
static int read_memory(struct mspack_file *f, void *out, int n)
{
    struct memory *m=(struct memory *)f;
    if (n<0 || m->writing || check(m->owner)) return -1;
    if ((uint32_t)n>m->size-m->position) n=(int)(m->size-m->position);
    memcpy(out,m->input+m->position,(size_t)n); m->position+=(uint32_t)n; return n;
}
static int write_memory(struct mspack_file *f, void *in, int n)
{
    struct memory *m=(struct memory *)f;
    if (n<0 || !m->writing || check(m->owner)) return -1;
    if ((uint32_t)n>m->limit-m->position) { m->owner->over=1; return -1; }
    uint32_t need=m->position+(uint32_t)n;
    if (need>m->capacity) {
        uint32_t capacity=m->capacity ? m->capacity : 4096;
        while (capacity<need) capacity=capacity>m->limit/2 ? m->limit : capacity*2;
        uint8_t *p=realloc(m->output,capacity); if (!p) { m->owner->error=-ENOMEM; return -1; }
        m->output=p; m->capacity=capacity;
    }
    if (n) memcpy(m->output+m->position,in,(size_t)n);
    m->position=need; if (need>m->size) m->size=need; return n;
}
static int seek_memory(struct mspack_file *f, off_t offset, int mode)
{
    struct memory *m=(struct memory *)f;
    int64_t base=mode==MSPACK_SYS_SEEK_START ? 0 : mode==MSPACK_SYS_SEEK_CUR ? m->position :
                 mode==MSPACK_SYS_SEEK_END ? m->size : -1;
    if (base<0 || offset<-base || offset>(int64_t)m->size-base) return -1;
    m->position=(uint32_t)(base+offset); return 0;
}
static off_t tell_memory(struct mspack_file *f) { return ((struct memory *)f)->position; }
static void message_memory(struct mspack_file *f, const char *text, ...) { (void)f; (void)text; }
static void *allocate(struct mspack_system *s, size_t n)
{
    struct kwaj *k=(struct kwaj *)s;
    if (n>PP_PACKAGE_BYTES) return NULL;
    void *p=calloc(1,n ? n : 1); if (!p) k->error=-ENOMEM; return p;
}
static void release(void *p) { free(p); }
static void copy_memory(void *src, void *dest, size_t n) { memmove(dest,src,n); }
/* Reject an MSZIP tail the bit reader could synthesize: every block must be a
 * 2-byte length, "CK", data, and the stream must end with a zero length. */
static int mszip_blocks(const uint8_t *raw, uint32_t n, uint32_t at)
{
    while (at<=n && n-at>=2) {
        uint32_t block=(uint32_t)raw[at] | (uint32_t)raw[at+1]<<8; at+=2;
        if (!block) return at==n ? 0 : -EPROTO; /* nothing may follow the zero block */
        if (block<2 || block>n-at || raw[at]!='C' || raw[at+1]!='K') return -EPROTO;
        at+=block;
    }
    return -EPROTO;
}
/* End of the header fields the flags announce (szdd_kwaj_format.html order); the
 * compressed data may not start inside them. */
static int header_end(const uint8_t *p, uint32_t n, uint32_t *end)
{
    unsigned flags=(unsigned)p[12] | (unsigned)p[13]<<8; uint32_t at=14;
    if (flags&1u) at+=4;
    if (flags&2u) at+=2;
    for (unsigned bit=4;bit<=32;bit<<=1) {
        if (!(flags&bit)) continue;
        if (bit==4u || bit==32u) {
            if (at>n || n-at<2) return -EPROTO;
            at+=2u+((uint32_t)p[at] | (uint32_t)p[at+1]<<8);
        } else {
            unsigned max=bit==8u ? 9u : 4u, len=0; /* NUL-terminated, 8 / 3 characters */
            while (at+len<n && p[at+len] && len<max) len++;
            if (at+len>=n || p[at+len]) return -EPROTO;
            at+=len+1;
        }
    }
    if (at>n) return -EPROTO;
    *end=at; return 0;
}
int pp_kwaj_expand(const void *raw, uint32_t raw_bytes, uint32_t limit, void *ctx,
                   int (*poll)(void *), uint8_t **out, uint32_t *bytes)
{
    if (out) *out=NULL;
    if (bytes) *bytes=0;
    if (!raw || !out || !bytes || !poll || !limit) return -EINVAL;
    struct kwaj *k=calloc(1,sizeof(*k)); if (!k) return -ENOMEM;
    k->system=(struct mspack_system){open_memory,close_memory,read_memory,write_memory,seek_memory,tell_memory,
                                     message_memory,allocate,release,copy_memory,NULL};
    k->input=(struct memory){.input=raw,.size=raw_bytes,.owner=k};
    k->output=(struct memory){.writing=1,.limit=limit,.owner=k};
    k->ctx=ctx; k->poll=poll;
    int e=0;
    const uint8_t *p=raw;
    static const uint8_t signature[]={'K','W','A','J',0x88,0xf0,0x27,0xd1};
    if (raw_bytes<14 || memcmp(p,signature,sizeof(signature))) e=-EPROTO;
    unsigned method=raw_bytes>=10 ? (unsigned)p[8] | (unsigned)p[9]<<8 : 99u;
    if (!e && ((unsigned)p[12] | (unsigned)p[13]<<8)&~0x3fu) e=-EPROTO; /* only header flag bits 0-5 exist */
    uint32_t fields=0, data=0;
    if (!e) e=header_end(p,raw_bytes,&fields);
    if (!e) { data=(uint32_t)p[10] | (uint32_t)p[11]<<8; if (data<fields || data>raw_bytes) e=-EPROTO; }
    if (!e && method>4) e=-EOPNOTSUPP;
    if (!e && method==4) e=mszip_blocks(p,raw_bytes,data);
    struct mskwaj_decompressor *z=NULL; struct mskwajd_header *h=NULL;
    if (!e) { z=mspack_create_kwaj_decompressor(&k->system); if (!z) e=k->error ? k->error : -ENOMEM; }
    if (!e) { h=z->open(z,"input"); if (!h) e=k->error ? k->error : -EPROTO; }
    if (!e && (!(h->headers&MSKWAJ_HDR_HASLENGTH) || h->length<0)) e=-EPROTO;
    if (!e && (uint64_t)h->length>limit) e=-EFBIG;
    if (!e) {
        int r=z->extract(z,h,"output");
        if (k->error) e=k->error;
        else if (k->over) e=-EFBIG;
        else if (r) e=r==MSPACK_ERR_NOMEMORY ? -ENOMEM : -EPROTO;
        else if (k->output.size!=(uint64_t)h->length) e=-EPROTO;
    }
    if (h) z->close(z,h);
    if (z) mspack_destroy_kwaj_decompressor(z);
    int late=poll(ctx); if (!e && late) e=late>0 ? -EPROTO : late;
    if (e) free(k->output.output);
    else { *out=k->output.output ? k->output.output : malloc(1); *bytes=k->output.size; if (!*out) e=-ENOMEM; }
    free(k); return e;
}
