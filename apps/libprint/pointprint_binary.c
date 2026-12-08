/* Immutable, non-executing PE/NE inspection over the shared loaders.
 * SPDX-License-Identifier: MIT */
#include "pointprint_binary.h"
#include "../../sdk/pe/pe.h"
#include "../../sdk/win16/ne/ne.h"
#include <ciuki/sha256.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>

struct pp_binary {
    struct pp_binary_info info;
    uint8_t *bytes;
    struct pe_image *pe;
    struct ne_image *ne;
};
static int ascii(char *out, size_t cap, const void *bytes, size_t n)
{
    if (!n || n>=cap) return -ENAMETOOLONG;
    const uint8_t *s=bytes;
    for (size_t i=0;i<n;i++) if (s[i]<33 || s[i]>=127) return -EILSEQ;
    memcpy(out,s,n); out[n]=0; return 0;
}
static int module(char out[PP_NAME], const void *bytes, size_t n)
{
    char raw[PP_NAME]; int e=ascii(raw,sizeof(raw),bytes,n); if (e) return e;
    if (strchr(raw,'\\') || strchr(raw,'/') || strchr(raw,':')) return -EINVAL;
    e=pp_filename(raw,out);
    /* Core modules may be imported, although a package cannot own them. */
    if (e==-EACCES) {
        for (size_t i=0;i<=n;i++) out[i]=raw[i]>='A' && raw[i]<='Z' ? (char)(raw[i]+32) : raw[i];
        return 0;
    }
    return e;
}
static int string(char out[256], const char *s)
{ return ascii(out,256,s,strlen(s)); }
static int same(const char *a, const uint8_t *b, size_t n)
{
    if (strlen(a)!=n) return 0;
    for (size_t i=0;i<n;i++) {
        unsigned x=(unsigned char)a[i], y=b[i];
        if (x>='a' && x<='z') x-=32;
        if (y>='a' && y<='z') y-=32;
        if (x!=y) return 0;
    }
    return 1;
}
void pp_binary_close(struct pp_binary *b)
{
    if (!b) return;
    if (b->pe) free(b->pe->image);
    free(b->pe); free(b->ne); free(b->bytes); free(b);
}
struct visit {
    void *ctx;
    int (*fn)(void *, const struct pp_binary_import *);
    uint32_t modules, imports;
    int error;
};
static int event(struct visit *v, struct pp_binary_import *item)
{
    if (item->dependency) v->modules++; else v->imports++;
    if (v->modules>NE_MAX_MODULES || v->imports>NE_MAX_RELOCS) return -E2BIG;
    int e=v->fn ? v->fn(v->ctx,item) : 0;
    return e>0 ? -EINVAL : e;
}
static int pe_event(void *arg, const struct pe_import *i, unsigned dependency)
{
    struct visit *v=arg; struct pp_binary_import item={0}; item.dependency=dependency;
    int e=module(item.module,i->module,strlen(i->module));
    if (!e && !dependency) {
        if (i->name) e=string(item.name,i->name);
        else if (!(item.ordinal=i->ordinal)) e=-ENOEXEC;
    }
    if (!e) e=event(v,&item);
    if (e) v->error=e;
    return !e; /* shared PE visitor uses boolean success */
}
static int pe_module(void *arg, const struct pe_import *i) { return pe_event(arg,i,1); }
static int pe_symbol(void *arg, const struct pe_import *i) { return pe_event(arg,i,0); }
static int walk(const struct pp_binary *b, struct visit *v)
{
    if (b->pe) {
        if (!pe_walk_imports(b->pe,v,pe_module,pe_symbol)) return v->error ? v->error : -ENOEXEC;
        return 0;
    }
    const struct ne_image *n=b->ne;
    for (uint32_t i=0;i<n->module_count;i++) {
        struct pp_binary_import item={.dependency=1};
        struct ne_string s=n->modules[i];
        int e=module(item.module,n->bytes+s.offset,s.length); if (e) return e;
        e=event(v,&item); if (e) return e;
    }
    uint32_t imp=n->ne_offset+pe_u16(n->bytes+n->ne_offset+42);
    for (uint32_t i=0;i<n->reloc_count;i++) {
        const struct ne_reloc *r=&n->relocs[i]; unsigned kind=r->flags&3;
        if (kind!=1 && kind!=2) continue;
        struct pp_binary_import item={0}; struct ne_string s=n->modules[r->target1-1];
        int e=module(item.module,n->bytes+s.offset,s.length); if (e) return e;
        if (kind==1) item.ordinal=r->target2;
        else {
            uint32_t at=imp+r->target2;
            e=ascii(item.name,sizeof(item.name),n->bytes+at+1,n->bytes[at]);
        }
        if (!e) e=event(v,&item);
        if (e) return e;
    }
    return 0;
}
/* Symbolic addresses validate chains and patch bounds in temporary buffers.
 * They are never installed selectors, executable pointers or resolved imports. */
static int symbolic(void *ctx, const struct ne_image *n, uint16_t m, uint16_t o,
                    struct ne_string s, struct ne_address *a)
{
    (void)ctx; (void)n; (void)m; (void)o; (void)s;
    a->selector=0xfff7; a->offset=0; return 0;
}
static int ne_chains(struct ne_image *n, struct ne_error *err)
{
    struct ne_buffer *store=calloc(n->segment_count ? n->segment_count : 1,sizeof(*store));
    struct ne_workspace *work=malloc(sizeof(*work));
    if (!store || !work) { free(store); free(work); return -ENOMEM; }
    int e=0;
    for (uint32_t i=0;!e && i<n->segment_count;i++) {
        store[i].size=n->segments[i].allocation;
        store[i].bytes=calloc(1,store[i].size ? store[i].size : 1);
        store[i].selector=(uint16_t)(7+8*i);
        if (!store[i].bytes) e=-ENOMEM;
        else if (ne_load_segment_ex(n,(uint16_t)(i+1),store[i],NE_POLICY_OSFIXUP,err)) e=-ENOEXEC;
    }
    for (uint32_t i=0;!e && i<n->segment_count;i++)
        if (ne_relocate_segment_ex(n,(uint16_t)(i+1),store,n->segment_count,symbolic,NULL,
                                  work,NE_POLICY_OSFIXUP,err)) e=-ENOEXEC;
    for (uint32_t i=0;i<n->segment_count;i++) free(store[i].bytes);
    free(store); free(work); return e;
}
static int forwarder(char out[256], const char *s)
{
    int e=string(out,s); if (e) return e;
    char *dot=strrchr(out,'.'); if (!dot || dot==out || !dot[1]) return -ENOEXEC;
    char mod[PP_NAME]; e=module(mod,out,(size_t)(dot-out)); if (e) return e;
    if (dot[1]=='#') {
        uint32_t ordinal=0;
        for (const char *p=dot+2;*p;p++) {
            if (*p<'0' || *p>'9' || ordinal>6553) return -ENOEXEC;
            ordinal=ordinal*10+(unsigned)(*p-'0');
        }
        if (!ordinal || ordinal>65535) return -ENOEXEC;
    }
    return 0;
}
/* Bound shared-parser work before its full structural walks. No source
 * directory/thunk list may multiply the work through repeated aliases.
 * fx-gta3 round 2 (F1): the static import list is read as sdk/pe/pe.c
 * import_descriptor reads it (Wine 10.0 fixup_imports): it is walked whenever
 * the directory has an RVA, whatever its Size, and ends at the first
 * descriptor whose Name or FirstThunk is 0. An OriginalFirstThunk outside
 * [SizeOfHeaders, SizeOfImage) falls back to FirstThunk, and so does an
 * in-image one whose first word is 0 (contract [F5]), exactly as the walk that
 * follows. Every
 * descriptor, empty lists included, counts against NE_MAX_MODULES, and every
 * thunk read against NE_MAX_RELOCS, so the budget covers the shared walk's
 * whole descriptor and thunk work. */
static int pe_budget(struct pe_image *p)
{
    struct pe_directory d=p->dirs[0];
    if (d.size) {
        const uint8_t *t=pe_span(p,d.rva,40); if (!t || d.size<40) return -ENOEXEC;
        if (pe_u32(t+20)>NE_MAX_ENTRIES || pe_u32(t+24)>NE_MAX_NAMES) return -E2BIG;
    }
    d=p->dirs[1]; if (!d.rva) return 0;
    unsigned modules=0, symbols=0;
    for (uint32_t n=0;;n++) {
        /* n<=NE_MAX_MODULES (checked below), and descriptor n-1 lay
         * inside the image, so the RVA sum cannot wrap. */
        const uint8_t *t=pe_span(p,d.rva+n*20,20); if (!t) return -ENOEXEC;
        uint32_t ilt=pe_u32(t), name=pe_u32(t+12), iat=pe_u32(t+16);
        if (!name || !iat) return 0;
        if (++modules>NE_MAX_MODULES) return -E2BIG;
        if (ilt && (ilt<p->headers || ilt>=p->size)) ilt=0;
        if (ilt) {
            const uint8_t *f=pe_span(p,ilt,4); if (!f) return -ENOEXEC;
            if (!pe_u32(f)) ilt=0;
        }
        uint32_t lookup=ilt ? ilt : iat;
        for (uint32_t i=0;;i++) {
            if (i>NE_MAX_RELOCS || lookup>UINT32_MAX-i*4) return -E2BIG;
            const uint8_t *v=pe_span(p,lookup+i*4,4); if (!v) return -ENOEXEC;
            if (!pe_u32(v)) break;
            if (++symbols>NE_MAX_RELOCS) return -E2BIG;
        }
    }
}
static int name_order(const void *a, const void *b)
{ return strcmp(*(const char *const *)a,*(const char *const *)b); }
static int pe_exports(struct pp_binary *b)
{
    struct pe_image *p=b->pe; struct pe_directory d=p->dirs[0]; if (!d.size) return 0;
    const uint8_t *t=p->image+d.rva;
    uint32_t nf=pe_u32(t+20), nn=pe_u32(t+24), base=pe_u32(t+16);
    if ((uint64_t)base+nf>0x100000000ull) return -ENOEXEC;
    if (nf>NE_MAX_ENTRIES || nn>NE_MAX_NAMES) return -E2BIG;
    const char **names=calloc(nn ? nn : 1,sizeof(*names)); if (!names) return -ENOMEM;
    int result=0;
    for (uint32_t i=0;!result && i<nn;i++) {
        char text[256]; names[i]=pe_string(p,pe_u32(p->image+pe_u32(t+32)+i*4));
        result=string(text,names[i]);
    }
    if (!result) {
        qsort(names,nn,sizeof(*names),name_order);
        for (uint32_t i=1;i<nn;i++) if (!strcmp(names[i-1],names[i])) { result=-EEXIST; break; }
    }
    free(names); if (result) return result;
    for (uint32_t i=0;i<nf;i++) {
        uint32_t rva=pe_u32(p->image+pe_u32(t+28)+i*4); if (!rva) continue;
        if (!(base+i)) return -ENOEXEC;
        if (++b->info.exports>NE_MAX_ENTRIES) return -E2BIG;
        if (rva>=d.rva && rva-d.rva<d.size) {
            char text[256]; int e=forwarder(text,pe_string(p,rva)); if (e) return e;
            if (strlen(text)>=d.size-(rva-d.rva)) return -ENOEXEC;
        }
    }
    return 0;
}
int pp_binary_open_limit(const void *bytes, size_t size, uint32_t view_limit, struct pp_binary **out, const char **reason)
{
    if (out) *out=NULL;
    if (reason) *reason="invalid-argument";
    if (!out || !bytes) return -EINVAL;
    if (size>PP_FILE_BYTES) { if (reason) *reason="file-work-limit"; return -EFBIG; }
    if (size<64) { if (reason) *reason="dos-header-truncated"; return -ENOEXEC; }
    struct pp_binary *b=calloc(1,sizeof(*b)); if (!b) return -ENOMEM;
    b->bytes=malloc(size); if (!b->bytes) { pp_binary_close(b); return -ENOMEM; }
    memcpy(b->bytes,bytes,size); const uint8_t *f=b->bytes; uint32_t off=pe_u32(f+60);
    int e=-ENOEXEC; const char *why="image-not-pe-or-ne";
    if (f[0]!='M' || f[1]!='Z' || off<64 || off>size-2) goto done;
    if (f[off]=='P' && f[off+1]=='E') {
        b->info.kind=PP_BINARY_PE; struct pe_error err={0};
        b->pe=calloc(1,sizeof(*b->pe)); if (!b->pe) { e=-ENOMEM; goto done; }
        if (!pe_parse(b->pe,f,(uint32_t)size,&err,NULL)) { why=err.reason; goto done; }
        /* error is stack-owned only during this call. */
        if (!(b->pe->flags&0x2000) || b->pe->subsystem!=2) { why="not-windows-dll"; goto done; }
        if (b->pe->size>PP_PACKAGE_BYTES || b->pe->size>view_limit) { e=-EFBIG; why="image-work-limit"; goto done; }
        b->info.view_bytes=b->pe->size;
        if (b->pe->dirs[13].size) { e=-EOPNOTSUPP; why="delay-imports-unsupported"; goto done; }
        b->pe->image=malloc(b->pe->size); if (!b->pe->image) { e=-ENOMEM; goto done; }
        if (!pe_copy_image(b->pe,b->pe->image)) { why=err.reason; goto done; }
        e=pe_budget(b->pe); if (e) { why="binary-work-or-table-limit"; goto done; }
        if (!pe_validate_mechanism(b->pe)) { e=-ENOEXEC; why=err.reason; goto done; }
        e=pe_exports(b); if (e) { why="export-inventory-invalid"; goto done; }
        b->pe->error=NULL;
    } else if (f[off]=='N' && f[off+1]=='E') {
        if (size>view_limit) { e=-EFBIG; why="image-work-limit"; goto done; }
        b->info.view_bytes=(uint32_t)size;
        b->info.kind=PP_BINARY_NE; struct ne_error err={0};
        b->ne=calloc(1,sizeof(*b->ne)); if (!b->ne) { e=-ENOMEM; goto done; }
        if (ne_parse(f,(uint32_t)size,b->ne,&err) || ne_load_policy_ex(b->ne,NE_POLICY_OSFIXUP,&err)) {
            why=ne_rule_name(err.rule); goto done;
        }
        if (!(b->ne->flags&NE_MODULE_LIBRARY)) { why="not-windows-dll"; goto done; }
        e=ne_chains(b->ne,&err); if (e) { why=e==-ENOMEM ? "allocation-failed" : ne_rule_name(err.rule); goto done; }
        for (uint32_t i=0;i<b->ne->name_count;i++) {
            if (!b->ne->names[i].ordinal) continue; /* module/description, not a symbol */
            struct ne_string s=b->ne->names[i].text; char text[256];
            e=ascii(text,sizeof(text),f+s.offset,s.length); if (e) { why="export-name-invalid"; goto done; }
        }
        for (uint32_t i=0;i<b->ne->entry_count;i++) if (b->ne->entries[i].kind!=NE_UNUSED) b->info.exports++;
    } else goto done;
    {
        struct visit v={0}; e=walk(b,&v); if (e) { why="import-inventory-invalid"; goto done; }
        b->info.modules=v.modules; b->info.imports=v.imports;
        struct sha256_ctx h; sha256_init(&h); sha256_update(&h,b->bytes,size); sha256_final(&h,b->info.digest);
    }
    *out=b; if (reason) *reason=NULL; return 0;
 done:
    pp_binary_close(b); if (reason) *reason=why; return e;
}
int pp_binary_open(const void *bytes, size_t size, struct pp_binary **out, const char **reason)
{ return pp_binary_open_limit(bytes,size,PP_PACKAGE_BYTES,out,reason); }
int pp_binary_info(const struct pp_binary *b, struct pp_binary_info *out)
{
    if (!out) return -EINVAL; memset(out,0,sizeof(*out)); if (!b) return -EINVAL;
    *out=b->info; return 0;
}
int pp_binary_imports(const struct pp_binary *b, void *ctx, int (*fn)(void *, const struct pp_binary_import *))
{
    if (!b || !fn) return -EINVAL;
    struct visit v={.ctx=ctx,.fn=fn}; return walk(b,&v);
}
int pp_binary_export(const struct pp_binary *b, const char *name, uint32_t ordinal, struct pp_binary_export *out)
{
    if (!out) return -EINVAL; memset(out,0,sizeof(*out));
    if (!b || (!!name==!!ordinal)) return -EINVAL;
    if (name) { char text[256]; int e=string(text,name); if (e) return e; }
    if (b->ne) {
        const struct ne_image *n=b->ne;
        if (name) for (uint32_t i=0;i<n->name_count;i++) {
            const struct ne_name *s=&n->names[i];
            if (s->ordinal && same(name,n->bytes+s->text.offset,s->text.length)) { ordinal=s->ordinal; break; }
        }
        if (!ordinal || ordinal>n->entry_count) return -ENOENT;
        const struct ne_entry *entry=&n->entries[ordinal-1]; if (entry->kind==NE_UNUSED) return -ENOENT;
        out->kind=entry->kind==NE_CONSTANT ? PP_EXPORT_CONSTANT :
                  n->segments[entry->segment-1].flags&NE_SEG_DATA ? PP_EXPORT_DATA : PP_EXPORT_CODE;
    } else {
        struct pe_image *p=b->pe; struct pe_directory d=p->dirs[0]; if (!d.size) return -ENOENT;
        const uint8_t *t=p->image+d.rva; uint32_t base=pe_u32(t+16), nf=pe_u32(t+20);
        if (name) for (uint32_t i=0;i<pe_u32(t+24);i++) {
            const char *s=pe_string(p,pe_u32(p->image+pe_u32(t+32)+i*4));
            if (!strcmp(name,s)) { ordinal=base+pe_u16(p->image+pe_u32(t+36)+i*2); break; }
        }
        if (!ordinal || ordinal<base || ordinal-base>=nf) return -ENOENT;
        uint32_t rva=pe_u32(p->image+pe_u32(t+28)+(ordinal-base)*4); if (!rva) return -ENOENT;
        out->kind=PP_EXPORT_DATA;
        if (rva>=d.rva && rva-d.rva<d.size) {
            int e=forwarder(out->forwarder,pe_string(p,rva)); if (e) { memset(out,0,sizeof(*out)); return e; }
            out->kind=PP_EXPORT_FORWARDER;
        } else for (uint32_t i=0;i<p->section_count;i++) {
            const struct pe_section *s=&p->sections[i];
            if (rva>=s->rva && rva-s->rva<s->span && (s->flags&0x20000000)) out->kind=PP_EXPORT_CODE;
        }
    }
    out->ordinal=ordinal; return 0;
}

struct links {
    struct pp_binary_module *modules;
    unsigned count;
    void *ctx;
    int (*host)(void *, enum pp_binary_kind, const char *, const char *, uint32_t);
    enum pp_binary_kind kind;
    struct pp_binary_links result;
};
static int core_identity(const char *name)
{
    static const char *const reserved[]={"kernel","kernel32","user","user32","gdi","gdi32",
                                         "krnl386","winspool","ntdll"};
    const char *dot=strchr(name,'.'); size_t n=dot ? (size_t)(dot-name) : strlen(name);
    for (unsigned i=0;i<sizeof(reserved)/sizeof(*reserved);i++)
        if (strlen(reserved[i])==n && !memcmp(name,reserved[i],n)) return 1;
    return 0;
}
static int find_module(const struct links *l, const char *name)
{
    int found=-ENOENT;
    for (unsigned i=0;i<l->count;i++) {
        const char *file=l->modules[i].file; const struct pp_binary *b=l->modules[i].image;
        int match=!strcmp(name,file);
        if (!strchr(name,'.')) {
            const char *dot=strrchr(file,'.');
            if (dot && (!strcmp(dot,".dll") || !strcmp(dot,".drv") || !strcmp(dot,".exe")) &&
                strlen(name)==(size_t)(dot-file) && !memcmp(name,file,(size_t)(dot-file))) match=1;
        }
        if (b->ne && !strchr(name,'.')) for (uint32_t j=0;j<b->ne->name_count;j++) {
            const struct ne_name *n=&b->ne->names[j];
            if (!n->nonresident && !n->ordinal && same(name,b->bytes+n->text.offset,n->text.length)) match=1;
        }
        if (match) { if (found>=0) return -EEXIST; found=(int)i; }
    }
    return found;
}
static int resolve_link(struct links *l, const char *module_name, const char *name, uint32_t ordinal, unsigned depth)
{
    if (depth>8u) return -E2BIG;
    int index=find_module(l,module_name);
    if (index==-ENOENT) {
        if (!l->host) return -ENOENT;
        int e=l->host(l->ctx,l->kind,module_name,name,ordinal); return e>0 ? -EINVAL : e;
    }
    if (index<0) return index;
    const struct pp_binary *b=l->modules[index].image;
    if (b->info.kind!=l->kind) return -EOPNOTSUPP;
    if (!name && !ordinal) return 0;
    struct pp_binary_export out; int e=pp_binary_export(b,name,ordinal,&out); if (e) return e;
    if (out.kind!=PP_EXPORT_FORWARDER) return 0;
    if (++l->result.forwarders>NE_MAX_RELOCS) return -E2BIG;
    char *dot=strrchr(out.forwarder,'.'); char target[PP_NAME];
    e=module(target,out.forwarder,(size_t)(dot-out.forwarder)); if (e) return e;
    name=dot+1; ordinal=0;
    if (*name=='#') { for (const char *p=name+1;*p;p++) ordinal=ordinal*10+(unsigned)(*p-'0'); name=NULL; }
    return resolve_link(l,target,name,ordinal,depth+1);
}
static int link_import(void *ctx, const struct pp_binary_import *i)
{
    struct links *l=ctx;
    if (i->dependency) { if (++l->result.modules>NE_MAX_MODULES) return -E2BIG; }
    else if (++l->result.imports>NE_MAX_RELOCS) return -E2BIG;
    return resolve_link(l,i->module,i->dependency || !i->name[0] ? NULL : i->name,i->ordinal,0);
}
int pp_binary_link(const struct pp_binary_module *modules, unsigned count, void *ctx,
                   int (*host)(void *, enum pp_binary_kind, const char *, const char *, uint32_t),
                   struct pp_binary_links *out)
{
    if (!out) return -EINVAL; memset(out,0,sizeof(*out));
    if (!modules || !count || count>PP_FILES) return -EINVAL;
    struct links l={.count=count,.ctx=ctx,.host=host};
    l.modules=malloc(count*sizeof(*l.modules)); if (!l.modules) return -ENOMEM;
    memcpy(l.modules,modules,count*sizeof(*l.modules));
    int e=0; uint64_t work=0;
    for (unsigned i=0;!e && i<count;i++) {
        const struct pp_binary_module *m=&l.modules[i];
        char file[PP_NAME];
        if (!m->image || !memchr(m->file,0,PP_NAME)) { e=-EINVAL; break; }
        e=pp_filename(m->file,file); if (e) break;
        if (strchr(m->file,'/') || strchr(m->file,'\\') || strchr(m->file,':') || strcmp(file,m->file)) { e=-EINVAL; break; }
        if (core_identity(file)) { e=-EACCES; break; }
        if (m->image->ne) for (uint32_t j=0;j<m->image->ne->name_count;j++) {
            const struct ne_name *n=&m->image->ne->names[j];
            if (n->nonresident || n->ordinal) continue;
            e=module(file,m->image->bytes+n->text.offset,n->text.length);
            if (!e && core_identity(file)) e=-EACCES;
            if (e) break;
        }
        if (e) break;
        for (unsigned j=0;j<i;j++) if (!strcmp(m->file,l.modules[j].file)) { e=-EEXIST; break; }
        work+=m->image->pe ? m->image->pe->size : m->image->ne->size;
        if (work>PP_PACKAGE_BYTES) e=-EFBIG;
    }
    for (unsigned i=0;!e && i<count;i++) {
        l.kind=l.modules[i].image->info.kind;
        e=pp_binary_imports(l.modules[i].image,&l,link_import);
    }
    if (!e) *out=l.result;
    free(l.modules); return e;
}
