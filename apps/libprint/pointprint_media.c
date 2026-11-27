/* Bounded source-media adapter over the existing two-pass staging engine.
 * Format references and limitations: printing-point-and-print.md, Round 5.
 * Authored here; no upstream implementation vendored. SPDX-License-Identifier: MIT */
#include "pointprint_media.h"
#include "pointprint_stage.h"
#include <ciuki/sha256.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>

static void number(struct sha256_ctx *h, uint32_t n)
{
    uint8_t p[4]={(uint8_t)n,(uint8_t)(n>>8),(uint8_t)(n>>16),(uint8_t)(n>>24)};
    sha256_update(h,p,4);
}
static void text_hash(struct sha256_ctx *h, const char *s)
{ number(h,(uint32_t)strlen(s)); sha256_update(h,s,strlen(s)); }
static int text(const char *s, size_t cap)
{
    const char *end=memchr(s,0,cap); if (!end) return -EINVAL;
    for (;s<end;s++) if ((unsigned char)*s<32 || (unsigned char)*s>=127) return -EILSEQ;
    return 0;
}
static int name(const char *s, size_t cap, int optional)
{
    if (text(s,cap)) return -EINVAL;
    if (optional && !*s) return 0;
    if (strchr(s,'\\') || strchr(s,'/') || strchr(s,':')) return -EINVAL;
    char canonical[PP_NAME]; int e=pp_filename(s,canonical);
    return e ? e : strcmp(s,canonical) ? -EINVAL : 0;
}
static int relative(const char *s)
{
    if (text(s,256)) return -EINVAL;
    if (!*s) return 0;
    for (;;) {
        const char *end=strchr(s,'\\'); size_t n=end ? (size_t)(end-s) : strlen(s);
        char part[PP_NAME]; if (!n || n>=sizeof(part)) return -EINVAL;
        memcpy(part,s,n); part[n]=0;
        int e=name(part,sizeof(part),0); if (e) return e;
        if (!end) return 0;
        s=end+1;
    }
}
static int metadata(const struct pp_inf_plan *p, enum pp_peer peer, const char *root,
                    struct pp_metadata *m, uint8_t digest[32])
{
    if (!p || !root || !p->count || p->count>PP_FILES) return -EINVAL;
    if (text(p->section,sizeof(p->section)) || !p->section[0] ||
        name(p->catalog,sizeof(p->catalog),1)) return -EINVAL;
    uint8_t registry[32]; int checked=pp_inf_registry_digest(p,registry);
    if (checked) return checked;
    struct pp_inf_plan *flat=malloc(sizeof(*flat)); if (!flat) return -ENOMEM;
    *flat=*p; flat->registry_count=0; uint64_t total=0; int e=0;
    for (unsigned i=0;!e && i<p->count;i++) {
        const struct pp_inf_file *f=&p->files[i];
        e=name(f->source,sizeof(f->source),0);
        if (!e) e=name(f->destination,sizeof(f->destination),0);
        if (!e) e=relative(f->subdir);
        if (!e) e=name(f->tag,sizeof(f->tag),1);
        if (!e) e=text(f->description,sizeof(f->description));
        if (!e && ((f->flags & ~3u) || f->flags==3u)) e=-EOPNOTSUPP;
        if (!e && f->declared_bytes>PP_FILE_BYTES) e=-EFBIG;
        total+=f->declared_bytes;
        if (!e && total>PP_PACKAGE_BYTES) e=-EFBIG;
        if (!e) { strcpy(flat->files[i].source,f->destination); flat->files[i].subdir[0]=0; }
    }
    if (!e) e=pp_inf_metadata(flat,peer,root,m);
    free(flat); if (e) return e;
    for (unsigned i=0;i<p->count;i++) {
        const struct pp_inf_file *f=&p->files[i];
        if (strlen(root)+strlen(f->subdir)+strlen(f->source)+(f->subdir[0] ? 2u : 1u)>=PP_PATH)
            return -ENAMETOOLONG;
    }
    if (*p->catalog) {
        unsigned i=0; for (;i<p->count;i++) if (!strcmp(p->catalog,p->files[i].destination)) break;
        if (i==p->count) return -ENOENT;
    }
    uint8_t md[32]; e=pp_metadata_digest(m,md); if (e) return e;
    struct sha256_ctx h; sha256_init(&h);
    static const char domain[]="CiukiOS Point and Print media plan 2";
    sha256_update(&h,domain,sizeof(domain)-1); sha256_update(&h,md,32);
    text_hash(&h,p->section); text_hash(&h,p->catalog);
    sha256_update(&h,p->inf_digest,32); sha256_update(&h,p->layout_digest,32);
    sha256_update(&h,registry,32);
    number(&h,p->count);
    for (unsigned i=0;i<p->count;i++) {
        const struct pp_inf_file *f=&p->files[i];
        text_hash(&h,f->destination); text_hash(&h,f->source); text_hash(&h,f->subdir);
        number(&h,f->disk); number(&h,f->flags); number(&h,f->declared_bytes);
        text_hash(&h,f->description); text_hash(&h,f->tag);
    }
    sha256_final(&h,digest); return 0;
}
int pp_media_digest(const struct pp_inf_plan *p, enum pp_peer peer, const char *root, uint8_t out[32])
{
    if (!out) return -EINVAL; memset(out,0,32);
    struct pp_metadata *m=malloc(sizeof(*m)); if (!m) return -ENOMEM;
    int e=metadata(p,peer,root,m,out); free(m); return e;
}
struct media {
    const struct pp_media_ops *ops;
    struct pp_stage *stage;
    struct pp_inf_plan plan;
    struct pp_metadata metadata;
    uint8_t binding[32], raw_digest[32], header[14];
    uint32_t handle, raw_bytes, raw_total, expanded, position, input, buffered, used;
    uint64_t generation, last;
    unsigned live, compressed, bits, flags, dictionary, match, remaining;
    uint8_t table[4096], buffer[PP_COPY_BYTES], scratch[PP_COPY_BYTES];
};
static uint64_t now(void *v) { struct media *c=v; return c->ops->now(c->ops->ctx); }
static int poll(void *v)
{
    struct media *c=v; uint64_t n=now(c);
    if (n<c->last) return -ETIMEDOUT;
    c->last=n; return c->ops->poll(c->ops->ctx);
}
static int check(struct media *c, uint64_t end)
{ int e=poll(c); return e ? e : c->last>=end ? -ETIMEDOUT : 0; }
static int raw_read(struct media *c, uint32_t off, void *p, unsigned n, uint64_t end)
{
    int e=check(c,end); if (e) return e;
    int got=c->ops->read(c->ops->ctx,c->handle,off,p,n,end);
    e=check(c,end); if (e) return e;
    return got<0 ? got : (unsigned)got>n ? -EPROTO : got;
}
static int raw_hash(struct media *c, uint64_t end, uint8_t out[32])
{
    struct sha256_ctx h; sha256_init(&h);
    for (uint32_t off=0;off<c->raw_bytes;) {
        unsigned n=c->raw_bytes-off; if (n>PP_COPY_BYTES) n=PP_COPY_BYTES;
        int got=raw_read(c,off,c->scratch,n,end);
        if (got<=0) return got ? got : -EIO;
        if (off<sizeof(c->header)) {
            unsigned head=(unsigned)sizeof(c->header)-off; if (head>(unsigned)got) head=(unsigned)got;
            if (memcmp(c->scratch,c->header+off,head)) return -ESTALE;
        }
        sha256_update(&h,c->scratch,(unsigned)got); off+=(unsigned)got;
    }
    int got=raw_read(c,c->raw_bytes,c->scratch,1,end);
    if (got) return got<0 ? got : -ESTALE;
    sha256_final(&h,out); return 0;
}
static int snapshot(void *v, uint64_t end, struct pp_metadata *out)
{
    struct media *c=v;
    struct pp_inf_plan *p=calloc(1,sizeof(*p)); if (!p) return -ENOMEM;
    int e=check(c,end);
    if (!e) e=c->ops->snapshot(c->ops->ctx,end,p);
    if (!e) e=check(c,end);
    uint8_t digest[32];
    if (!e) e=metadata(p,c->metadata.peer,c->metadata.source,out,digest);
    if (!e && memcmp(digest,c->binding,32)) e=-ESTALE;
    free(p); return e;
}
static void reset(struct media *c)
{
    c->position=0; c->input=14; c->buffered=c->used=c->bits=c->flags=c->remaining=0;
    c->dictionary=4096-16; memset(c->table,' ',sizeof(c->table));
}
static int close_source(void *v, uint32_t handle)
{
    struct media *c=v; if (!c->live || handle!=c->handle) return -EBADF;
    c->live=0; return c->ops->close(c->ops->ctx,handle);
}
static int open_source(void *v, const char *dest, uint64_t end, uint32_t *handle,
                       uint32_t *bytes, uint64_t *generation)
{
    struct media *c=v; if (c->live) return -EBUSY;
    unsigned index=0; for (;index<c->plan.count;index++) if (!strcmp(dest,c->plan.files[index].destination)) break;
    if (index==c->plan.count) return -EACCES;
    const struct pp_inf_file *f=&c->plan.files[index];
    char path[256+PP_NAME]; size_t a=strlen(f->subdir), b=strlen(f->source);
    memcpy(path,f->subdir,a); if (a) path[a++]='\\'; memcpy(path+a,f->source,b+1);
    int e=check(c,end); if (e) return e;
    int fallback=0;
    e=c->ops->open(c->ops->ctx,path,end,&c->handle,&c->raw_bytes,&c->generation);
    if (e==-ENOENT && strchr(f->source,'.') && f->source[b-1]!='_') {
        e=check(c,end); if (e) return e;
        path[a+b-1]='_'; fallback=1;
        e=c->ops->open(c->ops->ctx,path,end,&c->handle,&c->raw_bytes,&c->generation);
    }
    if (e==-ENOENT && strlen(f->tag)>=4 && !strcmp(f->tag+strlen(f->tag)-4,".cab")) return -EOPNOTSUPP;
    if (e) return e;
    c->live=1; c->compressed=0; c->expanded=c->raw_bytes;
    e=check(c,end);
    if (!e && (c->raw_bytes>PP_FILE_BYTES || c->raw_bytes>PP_PACKAGE_BYTES-c->raw_total)) e=-EFBIG;
    if (!e) c->raw_total+=c->raw_bytes;
    unsigned n=0;
    while (!e && n<sizeof(c->header) && n<c->raw_bytes) {
        unsigned want=(unsigned)sizeof(c->header)-n;
        if (want>c->raw_bytes-n) want=c->raw_bytes-n;
        int got=raw_read(c,n,c->header+n,want,end);
        if (got<=0) e=got ? got : -EIO; else n+=(unsigned)got;
    }
    static const uint8_t magic[8]={'S','Z','D','D',0x88,0xf0,0x27,0x33};
    if (!e && n>=4 && (!memcmp(c->header,"MSCF",4) || !memcmp(c->header,"KWAJ",4))) e=-EOPNOTSUPP;
    if (!e && n>=4 && !memcmp(c->header,"SZDD",4)) {
        if (n<14 || memcmp(c->header,magic,8)) e=-EPROTO;
        else if (c->header[8]!='A') e=-EOPNOTSUPP;
        else {
            unsigned last=c->header[9]; if (last>='A' && last<='Z') last+=32;
            if (fallback && last!=(unsigned char)f->source[b-1]) e=-EPROTO;
            c->expanded=(uint32_t)c->header[10] | (uint32_t)c->header[11]<<8 |
                (uint32_t)c->header[12]<<16 | (uint32_t)c->header[13]<<24;
            c->compressed=1; reset(c);
        }
    } else if (!e && fallback) e=-EPROTO;
    if (!e && c->expanded>PP_FILE_BYTES) e=-EFBIG;
    if (!e && f->declared_bytes && f->declared_bytes!=c->expanded) e=-EPROTO;
    if (!e) e=raw_hash(c,end,c->raw_digest);
    if (e) { (void)close_source(c,c->handle); return e; }
    *handle=c->handle; *bytes=c->expanded; *generation=c->generation; return 0;
}
static int byte(struct media *c, uint64_t end)
{
    if (c->input>=c->raw_bytes) return -EPROTO;
    if (c->used==c->buffered) {
        unsigned n=c->raw_bytes-c->input; if (n>PP_COPY_BYTES) n=PP_COPY_BYTES;
        int got=raw_read(c,c->input,c->buffer,n,end);
        if (got<=0) return got ? got : -EIO;
        c->buffered=(unsigned)got; c->used=0;
    }
    c->input++; return c->buffer[c->used++];
}
static int read_source(void *v, uint32_t handle, uint32_t off, void *out, unsigned n, uint64_t end)
{
    struct media *c=v; if (!c->live || handle!=c->handle) return -EBADF;
    if (!c->compressed) return raw_read(c,off,out,n,end);
    int e=check(c,end); if (e) return e;
    if (!off && c->position) reset(c);
    if (off!=c->position || off>c->expanded) return -EINVAL;
    if (n>c->expanded-off) n=c->expanded-off;
    uint8_t *p=out;
    for (unsigned i=0;i<n;i++) {
        unsigned value;
        if (!c->remaining) {
            if (!c->bits) {
                int b=byte(c,end); if (b<0) return b;
                c->flags=(unsigned)b; c->bits=8;
            }
            if (c->flags&1) {
                int b=byte(c,end); if (b<0) return b; value=(unsigned)b;
            } else {
                int low=byte(c,end); if (low<0) return low;
                int high=byte(c,end); if (high<0) return high;
                c->match=(unsigned)low | ((unsigned)high&0xf0)<<4;
                c->remaining=((unsigned)high&15)+3;
                if (c->remaining>c->expanded-c->position) return -EPROTO;
                value=c->table[c->match]; c->match=(c->match+1)&4095; c->remaining--;
            }
            c->bits--; c->flags>>=1;
        } else { value=c->table[c->match]; c->match=(c->match+1)&4095; c->remaining--; }
        p[i]=(uint8_t)value; c->table[c->dictionary]=(uint8_t)value;
        c->dictionary=(c->dictionary+1)&4095; c->position++;
    }
    if (c->position==c->expanded && (c->remaining || c->input!=c->raw_bytes)) return -EPROTO;
    e=check(c,end); return e ? e : (int)n;
}
static int inspect(void *v, uint32_t handle, uint64_t end, uint32_t *bytes, uint64_t *generation)
{
    struct media *c=v; if (!c->live || handle!=c->handle) return -EBADF;
    uint32_t raw=0; uint64_t gen=0; uint8_t digest[32]; int e=check(c,end);
    if (!e) e=c->ops->inspect(c->ops->ctx,handle,end,&raw,&gen);
    if (!e) e=check(c,end);
    if (!e && (raw!=c->raw_bytes || gen!=c->generation)) e=-ESTALE;
    if (!e) e=raw_hash(c,end,digest);
    if (!e && memcmp(digest,c->raw_digest,32)) e=-ESTALE;
    if (!e) { *bytes=c->expanded; *generation=gen; }
    return e;
}
static int begin(void *v) { return pp_stage_begin(((struct media *)v)->stage); }
static int sink_open(void *v,const char *n) { return pp_stage_open(((struct media *)v)->stage,n); }
static int write_sink(void *v,const void *p,unsigned n) { return pp_stage_write(((struct media *)v)->stage,p,n); }
static int finish(void *v) { return pp_stage_finish(((struct media *)v)->stage); }
static int seal(void *v,const struct pp_manifest *m) { return pp_stage_seal(((struct media *)v)->stage,m); }
static void abort_copy(void *v) { pp_stage_abort(((struct media *)v)->stage); }
int pp_media_copy(const struct pp_inf_plan *p, enum pp_peer peer, const char *root,
                  const struct pp_media_ops *o, struct pp_stage *stage, struct pp_manifest *out)
{
    if (!out) return -EINVAL; memset(out,0,sizeof(*out));
    if (!p || !o || !o->now || !o->poll || !o->snapshot || !o->open || !o->read || !o->inspect || !o->close ||
        !stage || stage->owned) return -EINVAL;
    struct media *c=calloc(1,sizeof(*c)); if (!c) return -ENOMEM;
    /* Validate the same owned snapshot subsequently used for source paths,
     * output names and registry binding; never reload the caller's plan after
     * validation. The caller must not mutate it during this initial copy. */
    c->plan=*p;
    int e=metadata(&c->plan,peer,root,&c->metadata,c->binding);
    if (!e) {
        c->ops=o; c->stage=stage; c->last=o->now(o->ctx);
        const struct pp_copy_ops copy={c,now,poll,snapshot,open_source,read_source,inspect,close_source,
            begin,sink_open,write_sink,finish,seal,abort_copy};
        e=pp_copy_package_bound(&c->metadata,c->binding,&copy,out);
        if (c->live) { int closed=close_source(c,c->handle); if (!e) e=closed; }
        if (e) { pp_stage_abort(stage); memset(out,0,sizeof(*out)); }
    }
    free(c); return e;
}
