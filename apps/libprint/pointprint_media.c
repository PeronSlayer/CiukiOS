/* Bounded source-media adapter over the existing two-pass staging engine.
 * Format references and limitations: printing-point-and-print.md, Round 5.
 * Authored here; no upstream implementation vendored. SPDX-License-Identifier: MIT */
#include "pointprint_media.h"
#include "pointprint_stage.h"
#include "pointprint_cab.h"
#include "pointprint_kwaj.h"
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
static int has_cab(const char *tag)
{ size_t n=strlen(tag); return n>=4 && !strcmp(tag+n-4,".cab"); }
/* The disk table: canonical entries in strictly ascending id, cabinet exactly
 * disk path + .cab tag, every plan file's disk present and identical. An empty
 * table is the legacy per-file form. *extra counts disks no file references. */
static int disks_valid(const struct pp_inf_plan *p, const char *root, unsigned *extra)
{
    *extra=0;
    if (p->disk_count>PP_INF_DISKS) return -EINVAL;
    for (unsigned i=0;i<p->disk_count;i++) {
        const struct pp_inf_disk *d=&p->disks[i];
        if (!d->id || (i && p->disks[i-1].id>=d->id)) return -EINVAL;
        int e=text(d->description,sizeof(d->description));
        if (!e) e=name(d->tag,sizeof(d->tag),1);
        if (!e) e=text(d->disk_path,sizeof(d->disk_path));
        if (!e) e=relative(d->disk_path);
        if (!e) e=text(d->cabinet,sizeof(d->cabinet));
        if (e) return e;
        if (!*d->description) return -EINVAL;
        char want[PP_PATH]={0};
        if (has_cab(d->tag)) {
            size_t a=strlen(d->disk_path);
            memcpy(want,d->disk_path,a); if (a) want[a++]='\\';
            strcpy(want+a,d->tag);
        }
        if (strcmp(want,d->cabinet)) return -EINVAL;
        if (strlen(root)+strlen(d->disk_path)+strlen(d->tag)+2>=PP_PATH) return -ENAMETOOLONG;
        unsigned used=0;
        for (unsigned j=0;!used && j<p->count;j++) used=p->files[j].disk==d->id;
        if (!used) {
            if (!*d->cabinet) return -EINVAL; /* only cabinet carriers may be unreferenced */
            (*extra)++;
        }
    }
    if (!p->disk_count) return 0;
    for (unsigned i=0;i<p->count;i++) {
        const struct pp_inf_file *f=&p->files[i]; unsigned k=0;
        for (;k<p->disk_count && p->disks[k].id!=f->disk;k++) {}
        if (k==p->disk_count) return -EINVAL;
        const struct pp_inf_disk *d=&p->disks[k];
        if (strcmp(d->description,f->description) || strcmp(d->tag,f->tag) ||
            strcmp(d->disk_path,f->disk_path) || strcmp(d->cabinet,f->cabinet)) return -EINVAL;
    }
    return 0;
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
        if (!e) e=relative(f->disk_path);
        if (e) break;
        size_t disk_path_bytes=strlen(f->disk_path);
        if (!e && (!f->disk || (disk_path_bytes &&
            (strncmp(f->subdir,f->disk_path,disk_path_bytes) ||
             (f->subdir[disk_path_bytes] && f->subdir[disk_path_bytes]!='\\'))))) e=-EINVAL;
        if (!e) e=name(f->tag,sizeof(f->tag),1);
        if (!e) e=text(f->description,sizeof(f->description));
        for (unsigned j=0;!e && j<i;j++) {
            const struct pp_inf_file *other=&p->files[j];
            if (other->disk==f->disk && (strcmp(other->tag,f->tag) ||
                strcmp(other->description,f->description) || strcmp(other->disk_path,f->disk_path))) e=-EINVAL;
        }
        if (!e && ((f->flags & ~3u) || f->flags==3u)) e=-EOPNOTSUPP;
        if (!e && f->declared_bytes>PP_FILE_BYTES) e=-EFBIG;
        total+=f->declared_bytes;
        if (!e && total>PP_PACKAGE_BYTES) e=-EFBIG;
        if (!e) {
            if (text(f->cabinet,sizeof(f->cabinet))) e=-EINVAL;
            else if (*f->cabinet) {
                const char *slash=strrchr(f->cabinet,'\\');
                const char *base=slash ? slash+1 : f->cabinet;
                size_t taglen=strlen(f->tag);
                if (taglen<4 || strcmp(f->tag+taglen-4,".cab") || strcmp(base,f->tag)) e=-EINVAL;
                else if (slash) {
                    size_t len=(size_t)(slash-f->cabinet); char dir[256];
                    if (!len || len>=sizeof(dir)) e=-EINVAL;
                    else { memcpy(dir,f->cabinet,len); dir[len]=0; e=relative(dir); }
                }
                if (!e && strlen(root)+strlen(f->cabinet)+1>=PP_PATH) e=-ENAMETOOLONG;
                if (!e && ((slash ? (size_t)(slash-f->cabinet) : 0)!=disk_path_bytes ||
                    strncmp(f->cabinet,f->disk_path,disk_path_bytes))) e=-EINVAL;
            } else if (strlen(f->tag)>=4 && !strcmp(f->tag+strlen(f->tag)-4,".cab")) e=-EINVAL;
        }
        if (!e) {
            strcpy(flat->files[i].source,f->destination); flat->files[i].subdir[0]=0;
            flat->files[i].cabinet[0]=0;
        }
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
    unsigned extra; e=disks_valid(p,root,&extra); if (e) return e;
    uint8_t md[32]; e=pp_metadata_digest(m,md); if (e) return e;
    struct sha256_ctx h; sha256_init(&h);
    unsigned cabinets=0; for (unsigned i=0;i<p->count;i++) if (p->files[i].cabinet[0]) cabinets=1;
    uint8_t zero[32]={0}; unsigned mapped=memcmp(p->media_digest,zero,32)!=0;
    /* Plan 5 appears only when a cabinet disk exists that no file references, so
     * every earlier plan keeps its digest. It always carries the root-map slot. */
    const char *domain=extra ? "CiukiOS Point and Print media plan 5" : /* l10n-ignore: digest domain tag */
        mapped ? "CiukiOS Point and Print media plan 4" : /* l10n-ignore: digest domain tag */
        cabinets ? "CiukiOS Point and Print media plan 3" : "CiukiOS Point and Print media plan 2"; /* l10n-ignore: digest domain tag */
    sha256_update(&h,domain,strlen(domain)); sha256_update(&h,md,32);
    if (mapped || extra) sha256_update(&h,p->media_digest,32);
    text_hash(&h,p->section); text_hash(&h,p->catalog);
    sha256_update(&h,p->inf_digest,32); sha256_update(&h,p->layout_digest,32);
    sha256_update(&h,registry,32);
    number(&h,p->count);
    for (unsigned i=0;i<p->count;i++) {
        const struct pp_inf_file *f=&p->files[i];
        text_hash(&h,f->destination); text_hash(&h,f->source); text_hash(&h,f->subdir);
        number(&h,f->disk); number(&h,f->flags); number(&h,f->declared_bytes);
        text_hash(&h,f->description); text_hash(&h,f->tag);
        if (cabinets || extra) text_hash(&h,f->cabinet);
        if (mapped || extra) text_hash(&h,f->disk_path);
    }
    if (extra) {
        number(&h,p->disk_count);
        for (unsigned i=0;i<p->disk_count;i++) {
            const struct pp_inf_disk *d=&p->disks[i];
            number(&h,d->id); text_hash(&h,d->description); text_hash(&h,d->tag);
            text_hash(&h,d->disk_path); text_hash(&h,d->cabinet);
        }
    }
    sha256_final(&h,digest); return 0;
}
int pp_media_digest(const struct pp_inf_plan *p, enum pp_peer peer, const char *root, uint8_t out[32])
{
    if (!out) return -EINVAL; memset(out,0,32);
    struct pp_metadata *m=malloc(sizeof(*m)); if (!m) return -ENOMEM;
    int e=metadata(p,peer,root,m,out); free(m); return e;
}
int pp_media_describe(const struct pp_inf_plan *p, enum pp_peer peer, const char *root,
                      struct pp_metadata *m, uint8_t binding[32])
{
    if (m) memset(m,0,sizeof(*m)); if (binding) memset(binding,0,32);
    if (!m || !binding) return -EINVAL;
    int e=metadata(p,peer,root,m,binding);
    if (e) { memset(m,0,sizeof(*m)); memset(binding,0,32); }
    return e;
}
/* One cabinet of a linked set. path/file name how it was located: a plan file
 * on its own declared disk, else beside the first cabinet. */
struct part {
    char name[PP_NAME], path[PP_PATH];
    int file, table; /* declaring plan file / disk-table entry, or -1 */
    uint32_t disk, bytes;
    uint64_t generation;
    uint8_t digest[32], *raw;
};
struct media {
    const struct pp_media_ops *ops;
    struct pp_stage *stage;
    struct pp_inf_plan plan;
    struct pp_metadata metadata;
    uint8_t binding[32], raw_digest[32], header[14];
    struct pp_cab *cab;
    uint8_t cab_digest[32];
    char cab_path[PP_PATH], member[PP_NAME];
    uint32_t cab_disk;
    char main_path[PP_PATH];
    struct part parts[PP_CAB_SET];
    unsigned cab_parts, main_part;
    struct {
        char path[PP_PATH];
        uint32_t disk;
        uint8_t digest[32];
        uint32_t bytes;
        uint64_t generation;
    } seen[PP_FILES];
    unsigned seen_count;
    uint64_t deadline;
    unsigned cabinet;
    uint32_t handle, raw_bytes, raw_total, cab_work, expanded, position, input, buffered, used;
    uint64_t generation, last;
    unsigned live, compressed, bits, flags, dictionary, match, remaining;
    uint8_t table[4096], buffer[PP_COPY_BYTES], scratch[PP_COPY_BYTES];
    uint8_t *kwaj, kwaj_digest[32]; /* expanded KWAJ member and the digest of the bytes it came from */
};
static uint64_t now(void *v) { struct media *c=v; return c->ops->now(c->ops->ctx); }
static int pp_media_poll(void *v)
{
    struct media *c=v; uint64_t n=now(c);
    if (n<c->last) return -ETIMEDOUT;
    c->last=n; return c->ops->poll(c->ops->ctx);
}
static int check(struct media *c, uint64_t end)
{ int e=pp_media_poll(c); return e ? e : c->last>=end ? -ETIMEDOUT : 0; }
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
    free(c->kwaj); c->kwaj=NULL;
    c->live=0; return c->ops->close(c->ops->ctx,handle);
}
static int cab_poll(void *v) { struct media *c=v; return check(c,c->deadline); }
/* Source the cabinets of a linked set through the single live handle: close the
 * first, read/hash each continuation completely (never opening a file that the
 * plan or the first cabinet's own link did not name), then reopen and re-hash
 * the first. Every part is bound by digest/size/generation to one snapshot. */
static int load_part(struct media *c, struct part *p, uint64_t end, int keep, int track)
{
    int e=check(c,end); if (e) return e;
    if (c->live) return -EBUSY;
    if ((p->file>=0 || p->table>=0) && c->ops->select) {
        struct pp_inf_file selected;
        if (p->table>=0) e=pp_inf_disk_file(&c->plan,(unsigned)p->table,&selected);
        else { selected=c->plan.files[p->file]; e=0; }
        if (!e) e=c->ops->select(c->ops->ctx,&selected,end);
        if (e>0) e=-EPROTO;
        if (!e) e=check(c,end);
        if (e) return e;
    }
    uint32_t handle=0, bytes=0; uint64_t generation=0;
    e=c->ops->open(c->ops->ctx,p->path,end,&handle,&bytes,&generation);
    if (e) return e>0 ? -EPROTO : e;
    c->live=1; c->handle=handle; c->raw_bytes=bytes; c->generation=generation;
    unsigned seen=0;
    if (track) for (;seen<c->seen_count;seen++)
        if (c->seen[seen].disk==p->disk && !strcmp(c->seen[seen].path,p->path)) break;
    unsigned fresh=track && seen==c->seen_count;
    e=check(c,end);
    if (!e && (bytes>PP_FILE_BYTES || (fresh && bytes>PP_PACKAGE_BYTES-c->raw_total))) e=-EFBIG;
    if (!e && fresh && seen==PP_FILES) e=-E2BIG;
    uint8_t *raw=NULL; uint8_t digest[32]; struct sha256_ctx h; sha256_init(&h);
    if (!e && keep) { raw=malloc(bytes ? bytes : 1); if (!raw) e=-ENOMEM; }
    for (uint32_t off=0;!e && off<bytes;) {
        unsigned n=bytes-off; if (n>PP_COPY_BYTES) n=PP_COPY_BYTES;
        int got=raw_read(c,off,c->scratch,n,end);
        if (got<=0) { e=got ? got : -EIO; break; }
        sha256_update(&h,c->scratch,(unsigned)got);
        if (raw) memcpy(raw+off,c->scratch,(unsigned)got);
        off+=(unsigned)got;
    }
    if (!e) { int got=raw_read(c,bytes,c->scratch,1,end); if (got) e=got<0 ? got : -ESTALE; }
    if (!e) sha256_final(&h,digest);
    int closed=close_source(c,handle); if (!e) e=closed;
    if (!e && track && !fresh && (memcmp(c->seen[seen].digest,digest,32) || c->seen[seen].bytes!=bytes ||
        c->seen[seen].generation!=generation)) e=-ESTALE;
    if (e) { free(raw); return e; }
    if (fresh) {
        strcpy(c->seen[seen].path,p->path); c->seen[seen].disk=p->disk;
        memcpy(c->seen[seen].digest,digest,32); c->seen[seen].bytes=bytes;
        c->seen[seen].generation=generation; c->seen_count++; c->raw_total+=bytes;
    }
    p->bytes=bytes; p->generation=generation; memcpy(p->digest,digest,32); p->raw=raw;
    return 0;
}
static int reopen_main(struct media *c, const struct pp_inf_file *f, const struct part *first, uint64_t end)
{
    int e=check(c,end); if (e) return e;
    if (c->ops->select) {
        struct pp_inf_file selected=*f;
        e=c->ops->select(c->ops->ctx,&selected,end);
        if (e>0) e=-EPROTO;
        if (!e) e=check(c,end);
        if (e) return e;
    }
    e=c->ops->open(c->ops->ctx,c->main_path,end,&c->handle,&c->raw_bytes,&c->generation);
    if (e) return e>0 ? -EPROTO : e;
    c->live=1;
    if (c->raw_bytes!=first->bytes || c->generation!=first->generation) return -ESTALE;
    uint8_t digest[32]; e=raw_hash(c,end,digest);
    return e ? e : memcmp(digest,first->digest,32) ? -ESTALE : 0;
}
/* Re-hash every other cabinet of the cached set before another member is served. */
static int parts_verify(struct media *c, const struct pp_inf_file *f, uint64_t end)
{
    struct part first; memset(&first,0,sizeof(first));
    first.bytes=c->raw_bytes; first.generation=c->generation; memcpy(first.digest,c->raw_digest,32);
    int e=close_source(c,c->handle); if (e) return e;
    for (unsigned i=0;!e && i<c->cab_parts;i++) {
        if (i==c->main_part) continue;
        struct part now=c->parts[i]; now.raw=NULL;
        e=load_part(c,&now,end,0,0);
        if (!e && (now.bytes!=c->parts[i].bytes || now.generation!=c->parts[i].generation ||
            memcmp(now.digest,c->parts[i].digest,32))) e=-ESTALE;
    }
    return e ? e : reopen_main(c,f,&first,end);
}
/* Locate a cabinet named only by a link: a plan file declaring it (its own
 * disk and path), else beside the main cabinet; never anywhere else. */
static int locate(struct media *c, const struct pp_inf_file *f, struct part *p)
{
    p->file=p->table=-1;
    for (unsigned i=0;i<c->plan.disk_count;i++) {
        const char *cabinet=c->plan.disks[i].cabinet; if (!*cabinet) continue;
        const char *slash=strrchr(cabinet,'\\');
        if (strcmp(slash ? slash+1 : cabinet,p->name)) continue;
        if (p->table>=0) return -EEXIST; /* two disks declare it: never guess */
        p->table=(int)i;
    }
    if (p->table>=0) {
        strcpy(p->path,c->plan.disks[p->table].cabinet); p->disk=c->plan.disks[p->table].id; return 0;
    }
    for (unsigned i=0;!c->plan.disk_count && i<c->plan.count;i++) {
        const char *cabinet=c->plan.files[i].cabinet; if (!*cabinet) continue;
        const char *slash=strrchr(cabinet,'\\');
        if (!strcmp(slash ? slash+1 : cabinet,p->name)) { p->file=(int)i; break; }
    }
    if (p->file>=0) {
        strcpy(p->path,c->plan.files[p->file].cabinet); p->disk=c->plan.files[p->file].disk; return 0;
    }
    if (strlen(f->disk_path)+strlen(p->name)+2>=PP_PATH) return -ENAMETOOLONG;
    if (f->disk_path[0]) { strcpy(p->path,f->disk_path); strcat(p->path,"\\"); } else p->path[0]=0;
    strcat(p->path,p->name); p->disk=f->disk; return 0;
}
static int fetch(struct media *c, const struct pp_inf_file *f, struct part *p, uint64_t end)
{
    int e=locate(c,f,p); if (e) return e;
    e=load_part(c,p,end,1,1);
    if (e==-ENOENT && strcmp(p->path,p->name)) { /* root fallback only after ENOENT */
        strcpy(p->path,p->name); e=load_part(c,p,end,1,1);
    }
    return e;
}
/* The named cabinet may be any member of its set: walk the previous links to
 * the head, then the next links to the tail. Every link must be reciprocal,
 * names never repeat and the set stays within PP_CAB_SET cabinets. */
static int set_open(struct media *c, const struct pp_inf_file *f, uint64_t end,
                    const uint8_t *raw, const struct pp_cab_link *main_link)
{
    struct part *parts=c->parts; memset(parts,0,sizeof(c->parts));
    struct part first; memset(&first,0,sizeof(first));
    first.bytes=c->raw_bytes; first.generation=c->generation; memcpy(first.digest,c->raw_digest,32);
    strcpy(parts[0].name,f->tag); strcpy(parts[0].path,c->main_path); parts[0].file=parts[0].table=-1; parts[0].disk=f->disk;
    parts[0].bytes=first.bytes; parts[0].generation=first.generation; memcpy(parts[0].digest,first.digest,32);
    unsigned n=1, before=0; int e=close_source(c,c->handle);
    struct pp_cab_link link=*main_link;
    while (!e && (link.flags&1u)) { /* backward, nearest first */
        if (n==PP_CAB_SET) { e=-E2BIG; break; }
        struct part *p=&parts[n]; strcpy(p->name,link.prev);
        for (unsigned i=0;i<n;i++) if (!strcmp(parts[i].name,p->name)) e=-EPROTO;
        if (e) break;
        e=fetch(c,f,p,end); if (e) break;
        e=pp_cab_link(p->raw,p->bytes,&link);
        if (!e && (!(link.flags&2u) || strcmp(link.next,parts[n-1].name))) e=-EPROTO;
        n++; before++;
    }
    /* parts[1..before] hold the earlier cabinets, nearest first: reverse them
     * and move the named cabinet behind them, leaving set order. */
    if (!e && before) {
        for (unsigned i=1,j=before;i<j;i++,j--) { struct part swap=parts[i]; parts[i]=parts[j]; parts[j]=swap; }
        struct part named=parts[0]; memmove(parts,parts+1,before*sizeof(parts[0])); parts[before]=named;
    }
    c->main_part=before;
    link=*main_link;
    while (!e && (link.flags&2u)) { /* forward */
        if (n==PP_CAB_SET) { e=-E2BIG; break; }
        struct part *p=&parts[n]; strcpy(p->name,link.next);
        for (unsigned i=0;i<n;i++) if (!strcmp(parts[i].name,p->name)) e=-EPROTO;
        if (e) break;
        e=fetch(c,f,p,end); if (e) break;
        e=pp_cab_link(p->raw,p->bytes,&link);
        if (!e && (!(link.flags&1u) || strcmp(link.prev,parts[n-1].name))) e=-EPROTO;
        n++;
    }
    if (!e) e=reopen_main(c,f,&first,end);
    if (!e) {
        struct pp_cab_part cp[PP_CAB_SET];
        for (unsigned i=0;i<n;i++) {
            cp[i].data=i==before ? raw : parts[i].raw; cp[i].bytes=parts[i].bytes;
        }
        c->deadline=end;
        e=pp_cab_open_set(cp,n,PP_PACKAGE_BYTES-c->cab_work,c,cab_poll,&c->cab);
    }
    for (unsigned i=0;i<PP_CAB_SET;i++) { free(parts[i].raw); parts[i].raw=NULL; }
    if (!e) c->cab_parts=n;
    return e;
}
static int cabinet_open(struct media *c, const struct pp_inf_file *f, uint64_t end)
{
    int e=raw_hash(c,end,c->raw_digest); if (e) return e;
    unsigned seen=0; for (;seen<c->seen_count;seen++)
        if (c->seen[seen].disk==f->disk && !strcmp(c->seen[seen].path,f->cabinet)) break;
    if (seen<c->seen_count && (memcmp(c->seen[seen].digest,c->raw_digest,32) ||
        c->seen[seen].bytes!=c->raw_bytes || c->seen[seen].generation!=c->generation)) return -ESTALE;
    if (!c->cab || c->cab_disk!=f->disk || strcmp(c->cab_path,f->cabinet) || memcmp(c->cab_digest,c->raw_digest,32)) {
        /* One decoded cabinet (set) cache, bounded by the same archive/folder caps.
         * Reopen/read/hash the held source before every reuse; the cache never
         * substitutes for source authorization, raw-byte or generation checks. */
        pp_cab_close(c->cab); c->cab=NULL; c->cab_path[0]=0; c->cab_parts=0;
        uint8_t *raw=malloc(c->raw_bytes ? c->raw_bytes : 1); if (!raw) return -ENOMEM;
        uint32_t at=0;
        while (!e && at<c->raw_bytes) {
            unsigned n=c->raw_bytes-at; if (n>PP_COPY_BYTES) n=PP_COPY_BYTES;
            int got=raw_read(c,at,raw+at,n,end);
            if (got<=0) e=got ? got : -EIO; else at+=(unsigned)got;
        }
        /* The decoded snapshot must be precisely the bytes hashed above. */
        uint8_t digest[32]; struct sha256_ctx hash;
        if (!e) {
            sha256_init(&hash); sha256_update(&hash,raw,c->raw_bytes); sha256_final(&hash,digest);
            if (memcmp(digest,c->raw_digest,32)) e=-ESTALE;
        }
        c->deadline=end;
        struct pp_cab_link link; memset(&link,0,sizeof(link));
        /* A malformed header is reported by the decoder below. */
        if (!e && pp_cab_link(raw,c->raw_bytes,&link)) link.flags=0;
        if (!e && link.flags) e=set_open(c,f,end,raw,&link);
        else if (!e) { e=pp_cab_open_limit(raw,c->raw_bytes,PP_PACKAGE_BYTES-c->cab_work,c,cab_poll,&c->cab); c->cab_parts=1; }
        free(raw); if (e) return e;
        c->cab_work+=pp_cab_work(c->cab);
        memcpy(c->cab_digest,c->raw_digest,32); strcpy(c->cab_path,f->cabinet);
        c->cab_disk=f->disk;
    } else if (c->cab_parts>1) {
        e=parts_verify(c,f,end); if (e) return e;
    }
    if (seen==c->seen_count) {
        if (seen==PP_FILES) return -E2BIG;
        strcpy(c->seen[seen].path,f->cabinet); memcpy(c->seen[seen].digest,c->raw_digest,32);
        c->seen[seen].disk=f->disk;
        c->seen[seen].bytes=c->raw_bytes; c->seen[seen].generation=c->generation; c->seen_count++;
    }
    strcpy(c->member,f->source);
    return pp_cab_size(c->cab,c->member,&c->expanded);
}
/* A KWAJ member is expanded whole (bounded by PP_FILE_BYTES) from exactly the
 * bytes hashed here; open_source then requires the held-handle hash to match. */
static int kwaj_poll(void *v) { struct media *c=v; return check(c,c->deadline); }
static int kwaj_open(struct media *c, uint64_t end)
{
    uint8_t *raw=malloc(c->raw_bytes ? c->raw_bytes : 1); if (!raw) return -ENOMEM;
    int e=0; uint32_t at=0;
    while (!e && at<c->raw_bytes) {
        unsigned n=c->raw_bytes-at; if (n>PP_COPY_BYTES) n=PP_COPY_BYTES;
        int got=raw_read(c,at,raw+at,n,end);
        if (got<=0) e=got ? got : -EIO; else at+=(unsigned)got;
    }
    if (!e) { struct sha256_ctx h; sha256_init(&h); sha256_update(&h,raw,c->raw_bytes); sha256_final(&h,c->kwaj_digest); }
    c->deadline=end;
    if (!e) e=pp_kwaj_expand(raw,c->raw_bytes,PP_FILE_BYTES,c,kwaj_poll,&c->kwaj,&c->expanded);
    free(raw); return e;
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
    if (c->ops->select) {
        /* Do not expose the owned plan to a callback retaining/mutating its
         * input. Subsequent paths and manifest still use the pinned record. */
        struct pp_inf_file selected=*f;
        e=c->ops->select(c->ops->ctx,&selected,end);
        if (e>0) e=-EPROTO;
        if (!e) e=check(c,end);
        if (e) return e;
    }
    int fallback=0;
    e=c->ops->open(c->ops->ctx,path,end,&c->handle,&c->raw_bytes,&c->generation);
    if (e==-ENOENT && strchr(f->source,'.') && f->source[b-1]!='_') {
        e=check(c,end); if (e) return e;
        path[a+b-1]='_'; fallback=1;
        e=c->ops->open(c->ops->ctx,path,end,&c->handle,&c->raw_bytes,&c->generation);
    }
    c->cabinet=0;
    if (e==-ENOENT && *f->cabinet) {
        e=check(c,end); if (e) return e;
        strcpy(c->main_path,f->cabinet);
        e=c->ops->open(c->ops->ctx,f->cabinet,end,&c->handle,&c->raw_bytes,&c->generation);
        if (e==-ENOENT && strcmp(f->cabinet,f->tag)) {
            e=check(c,end); if (e) return e;
            strcpy(c->main_path,f->tag);
            e=c->ops->open(c->ops->ctx,f->tag,end,&c->handle,&c->raw_bytes,&c->generation);
        }
        c->cabinet=!e;
    }
    if (e) return e;
    c->live=1; c->compressed=0; c->expanded=c->raw_bytes;
    e=check(c,end);
    unsigned charged=1;
    for (unsigned i=0;c->cabinet && i<c->seen_count;i++)
        if (c->seen[i].disk==f->disk && !strcmp(c->seen[i].path,f->cabinet)) charged=0;
    if (!e && (c->raw_bytes>PP_FILE_BYTES || (charged && c->raw_bytes>PP_PACKAGE_BYTES-c->raw_total))) e=-EFBIG;
    if (!e && charged) c->raw_total+=c->raw_bytes;
    unsigned n=0;
    while (!e && n<sizeof(c->header) && n<c->raw_bytes) {
        unsigned want=(unsigned)sizeof(c->header)-n;
        if (want>c->raw_bytes-n) want=c->raw_bytes-n;
        int got=raw_read(c,n,c->header+n,want,end);
        if (got<=0) e=got ? got : -EIO; else n+=(unsigned)got;
    }
    static const uint8_t magic[8]={'S','Z','D','D',0x88,0xf0,0x27,0x33};
    if (!e && c->cabinet) e=cabinet_open(c,f,end);
    else if (!e && n>=4 && !memcmp(c->header,"KWAJ",4)) e=kwaj_open(c,end);
    else if (!e && n>=4 && !memcmp(c->header,"MSCF",4)) e=-EOPNOTSUPP;
    else if (!e && n>=4 && !memcmp(c->header,"SZDD",4)) {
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
    if (!e && c->kwaj && memcmp(c->kwaj_digest,c->raw_digest,32)) e=-ESTALE;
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
    if (c->cabinet) {
        int e=check(c,end); if (e) return e;
        int got=pp_cab_read(c->cab,c->member,off,out,n);
        e=check(c,end); return e ? e : got;
    }
    if (c->kwaj) {
        int e=check(c,end); if (e) return e;
        if (off>c->expanded) return -EINVAL;
        if (n>c->expanded-off) n=c->expanded-off;
        memcpy(out,c->kwaj+off,n); return (int)n;
    }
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
        const struct pp_media_ops pinned=*o;
        c->ops=&pinned; c->stage=stage; c->last=pinned.now(pinned.ctx);
        const struct pp_copy_ops copy={c,now,pp_media_poll,snapshot,open_source,read_source,inspect,close_source,
            begin,sink_open,write_sink,finish,seal,abort_copy};
        e=pp_copy_package_bound(&c->metadata,c->binding,&copy,out);
        if (c->live) { int closed=close_source(c,c->handle); if (!e) e=closed; }
        if (e) { pp_stage_abort(stage); memset(out,0,sizeof(*out)); }
    }
    pp_cab_close(c->cab); free(c->kwaj); free(c); return e;
}
