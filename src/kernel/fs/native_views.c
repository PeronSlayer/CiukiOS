/* Common component walker for detached native generations. The bridge must
 * bind its physical lookup/security hooks before this can be installed.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/abi.h>
#include <ciuki/security.h>
#include "native_views.h"
#include "native_layout_names.h"

static const struct nl_table *aliases(const struct nl_views *v)
{ return &v->generation->bundle.tables[NL_ALIASES-NL_ALIASES]; }
static bool prefix(const char *path,const char *base)
{
    while(*base) {
        uint16_t a,b;
        if(!*path || path_decode(&path,&a) || path_decode(&base,&b) || path_upper(a)!=path_upper(b)) return false;
    }
    return !*path || *path=='/';
}
static int allocation(const struct nl_generation *g,uint32_t uid,uint64_t key,uint64_t generation,
                       struct nl_allocation *out)
{
    int e=nl_allocation_find(&g->bundle,uid,out); if(e) return e==-ENOENT?-EACCES:e;
    if(out->state!=1 || memcmp(out->sid,g->sid,sizeof(g->sid)) ||
       out->account_generation!=g->account_generation || !out->owner_generation || out->owner_generation>g->owner_generation ||
       (key && out->owner_key!=key) || (generation && out->owner_generation!=generation)) return -EACCES;
    return 0;
}
static int target(const struct nl_views *v,const uint8_t *p,uint32_t uid,char out[160])
{
    if(nl_u32(p+428)&1u) return -EACCES;
    const char *s=(const char *)p+224;
    if(nl_u32(p+424)==3) {
        if(!uid) {
            if(nl_u32(p+388)!=18 || !nl_text_equal(s+10,nl_name_profile_suffix(18,true))) return -EACCES;
            const char *temporary=nl_name_machine_path(68,true);
            memcpy(out,temporary,strlen(temporary)+1); return 0;
        }
        struct nl_allocation a; int e=allocation(v->generation,uid,0,0,&a); if(e) return e;
        size_t n=strlen(a.root),m=strlen(s+10);
        if(n+m>=160) return -ENAMETOOLONG;
        memcpy(out,a.root,n); memcpy(out+n,s+10,m+1);
    } else memcpy(out,s,160);
    return 0;
}
/* Conservative prefix-dependency graph includes dependencies activated by a
 * descendant lookup, not just exact source==target cycles. No heap allocation;
 * at most sixteen indices live on the admission stack. */
static int acyclic(const struct nl_views *v,uint32_t index,uint32_t uid,uint32_t stack[NL_VIEW_EXPANSIONS],unsigned depth)
{
    if(depth==NL_VIEW_EXPANSIONS) return -FS_ELOOP;
    for(unsigned i=0;i<depth;i++) if(stack[i]==index) return -FS_ELOOP;
    stack[depth]=index;
    struct nl_record r; int e=nl_table_record(aliases(v),index,&r); if(e) return e;
    if(nl_u32(r.data+428)&1u) return 0;
    char path[160]; e=target(v,r.data,uid,path); if(e) return e;
    for(uint32_t i=0;i<aliases(v)->count;i++) {
        struct nl_record next; e=nl_table_record(aliases(v),i,&next); if(e) return e;
        const char *source=(const char *)next.data+64;
        if(prefix(path,source) || prefix(source,path)) {
            e=acyclic(v,i,uid,stack,depth+1); if(e) return e;
        }
    }
    return 0;
}
int nl_views_prepare(struct nl_views *out,const struct nl_generation *g,const struct nl_view_ops *ops)
{
    if(!out || !g || !ops || !g->verified || g->layout!=1 || !ops->root || !ops->child ||
       !ops->check || !ops->admit || !ops->source) return -EINVAL;
    struct nl_views v={.generation=g,.ops=*ops};
    const struct nl_table *t=aliases(&v);
    if(t->kind!=NL_ALIAS) return -EIO;
    for(uint32_t i=0;i<t->count;i++) {
        struct nl_record r; int e=nl_table_record(t,i,&r); if(e) return e;
        const uint8_t *p=r.data;
        if(nl_u64(p+408)!=g->bundle.header.identity.volume || nl_u64(p+416)!=nl_u64(p+408)) return -EXDEV;
        if(nl_u32(p+424)==2) {
            struct nl_allocation a;
            /* Tombstones reserve deleted bindings and grant no traversal. */
            e=nl_allocation_find(&g->bundle,nl_u32(p+384),&a); if(e) return e;
            if(a.owner_key!=nl_u64(p+392) || a.owner_generation!=nl_u64(p+400) ||
               (!(nl_u32(p+428)&1u) && a.state!=1)) return -EACCES;
        }
        for(uint32_t j=0;j<i;j++)
            if(path_equal((const char *)p+64,(const char *)t->records+(size_t)j*512+64)) return -EIO;
        e=ops->admit(ops->ctx,&r); if(e) return e;
        uint32_t stack[NL_VIEW_EXPANSIONS];
        const struct nl_table *a=&g->bundle.tables[NL_ALLOCATIONS-NL_ALIASES];
        /* All authenticated session substitutions must be acyclic. */
        if(nl_u32(p+424)==3) {
            bool found=false;
            for(uint32_t j=0;j<a->count;j++) {
                const uint8_t *row=a->records+(size_t)j*512;
                if(nl_u32(row+68)!=1) continue;
                found=true; e=acyclic(&v,i,nl_u32(row+64),stack,0); if(e) return e;
            }
            if(!found) return -EACCES;
            if(nl_u32(p+388)==18 && nl_text_equal((const char *)p+234,nl_name_profile_suffix(18,true))) {
                e=acyclic(&v,i,0,stack,0); if(e) return e;
            }
        } else { e=acyclic(&v,i,0,stack,0); if(e) return e; }
    }
    const struct nl_table *policy=&g->bundle.tables[NL_POLICIES-NL_ALIASES];
    for(uint32_t i=0;i<policy->count;i++) {
        struct nl_record r; int e=nl_table_record(policy,i,&r); if(e) return e;
        if(nl_u32(r.data+228)!=2) continue;
        for(uint32_t j=0;j<i;j++) {
            const uint8_t *other=policy->records+(size_t)j*512;
            if(nl_u32(other+228)==2 && path_equal((const char *)other+64,(const char *)r.data+64)) return -EIO;
        }
    }
    v.ready=true; *out=v; return 0;
}
static int match(const struct nl_views *v,const char *path,struct nl_record *out)
{
    bool found=false;
    for(uint32_t i=0;i<aliases(v)->count;i++) {
        struct nl_record r; int e=nl_table_record(aliases(v),i,&r); if(e) return e;
        if(!path_equal(path,(const char *)r.data+64)) continue;
        /* One logical spelling cannot have two possible owners/targets. */
        if(found) return -EIO;
        *out=r; found=true;
    }
    return found?1:0;
}
static int walk(const struct nl_views *v,const struct security_subject *s,const struct nl_view_cursor *cwd,
                const char *path,bool missing,struct nl_view_result *r,unsigned *expansions)
{
    struct nl_view_cursor *c=&r->cursor;
    memset(r,0,sizeof(*r));
    if(*path!='/' && *path!='\\' && cwd) {
        const struct ciuki_credential *cred=security_subject_credential(s);
        if(!cred || cwd->subject!=s || cwd->uid!=cred->uid || cwd->session!=cred->session_id ||
           cwd->generation!=v->generation->bundle.header.identity.generation || cwd->depth>NL_VIEW_DEPTH ||
           cwd->ends[cwd->depth]>=sizeof(cwd->logical) || !nl_padded(cwd->logical,sizeof(cwd->logical))) return -ESTALE;
        for(unsigned i=0;i<=cwd->depth;i++)
            if(!cwd->nodes[i] || cwd->ends[i]>=sizeof(cwd->logical) ||
               (i && cwd->ends[i]<=cwd->ends[i-1])) return -ESTALE;
        if(strlen(cwd->logical)!=cwd->ends[cwd->depth]) return -ESTALE;
        *c=*cwd;
        for(uint32_t i=0;i<aliases(v)->count;i++) {
            struct nl_record r;int e=nl_table_record(aliases(v),i,&r);if(e) return e;
            if(prefix(c->logical,(const char *)r.data+64) && (e=v->ops.source(v->ops.ctx,&r,s))) return e;
        }
    } else {
        int e=v->ops.root(v->ops.ctx,&c->nodes[0]); if(e) return e;
        c->generation=v->generation->bundle.header.identity.generation;
        const struct ciuki_credential *cred=security_subject_credential(s);
        if(!cred) return -EACCES;
        c->subject=s;c->uid=cred->uid;c->session=cred->session_id;
        c->logical[0]='/'; c->ends[0]=1;
    }
    const char *p=path;
    for(;;) {
        void *current=c->nodes[c->depth];
        bool trailing=*p=='/' || *p=='\\';
        while(*p=='/' || *p=='\\') p++;
        int e=v->ops.check(v->ops.ctx,current,s,*p || trailing?POLICY_TRAVERSE:POLICY_READ); if(e) return e;
        if(!*p) { r->node=current; r->parent=c->depth?c->nodes[c->depth-1]:current; return 0; }
        const char *begin=p; while(*p && *p!='/' && *p!='\\') p++;
        size_t n=(size_t)(p-begin); if(n>=sizeof(r->leaf)) return -ENAMETOOLONG;
        memcpy(r->leaf,begin,n); r->leaf[n]=0;
        if(path_equal(r->leaf,".")) continue;
        if(path_equal(r->leaf,"..")) {
            if(c->depth) c->depth--;
            memset(c->logical+c->ends[c->depth],0,sizeof(c->logical)-c->ends[c->depth]);
            continue;
        }
        uint16_t units[256]; unsigned count;
        if(path_validate_name(r->leaf,units,&count)) return -EINVAL;
        if(c->depth==NL_VIEW_DEPTH) return -FS_ELOOP;
        size_t at=c->ends[c->depth],offset=at;
        if(c->depth) at++;
        if(at+n>=sizeof(c->logical)) return -ENAMETOOLONG;
        if(c->depth) c->logical[offset]='/';
        memcpy(c->logical+at,r->leaf,n+1);
        struct nl_record alias; e=match(v,c->logical,&alias); if(e<0) return e;
        void *next=0;
        if(e) {
            if(++*expansions>NL_VIEW_EXPANSIONS) return -FS_ELOOP;
            e=v->ops.source(v->ops.ctx,&alias,s); if(e) return e;
            const struct ciuki_credential *cred=security_subject_credential(s);
            char backing[160]; e=target(v,alias.data,cred->uid,backing); if(e) return e;
            /* Recursive frames have a bounded 16-view ceiling. The large
             * result/cursor lives in the caller's allocator, never a kernel
             * stack frame. */
            struct nl_view_result *resolved=fs_alloc(sizeof(*resolved)); if(!resolved) return -ENOMEM;
            e=walk(v,s,0,backing,false,resolved,expansions);
            if(!e) next=resolved->node;
            fs_free(resolved); if(e) return e;
        } else {
            char *actual=fs_alloc(FS_NAME_BYTES); if(!actual) return -ENOMEM;
            memset(actual,0,FS_NAME_BYTES);
            e=v->ops.child(v->ops.ctx,current,r->leaf,&next,actual);
            if(!e) {
                size_t k=0; while(k<FS_NAME_BYTES && actual[k]) k++;
                if(!k || k>=sizeof(r->leaf) || at+k>=sizeof(c->logical)) e=-ENAMETOOLONG;
                else { memset(c->logical+at,0,sizeof(c->logical)-at); memcpy(c->logical+at,actual,k); }
            }
            fs_free(actual);
            const char *tail=p; while(*tail=='/' || *tail=='\\') tail++;
            if(e==-ENOENT && missing && !*tail && !*p) {
                memset(c->logical+offset,0,sizeof(c->logical)-offset);
                r->parent=current; return 0;
            }
            if(e) return e;
        }
        e=v->ops.check(v->ops.ctx,next,s,*p?POLICY_TRAVERSE:POLICY_READ); if(e) return e;
        c->nodes[++c->depth]=next; c->ends[c->depth]=(uint16_t)strlen(c->logical);
    }
}
int nl_view_walk(const struct nl_views *v,const struct security_subject *s,const struct nl_view_cursor *cwd,
                 const char *path,bool missing,struct nl_view_result *out)
{
    if(!v || !v->ready || !s || !path || !*path || !out || !security_subject_live(s)) return -EACCES;
    const struct ciuki_credential *credential=security_subject_credential(s);
    if(!credential || credential->version!=1 || credential->size!=64 || credential->group_count>8 ||
       credential->uid==CIUKI_UID_INVALID) return -EACCES;
    /* Allocate the prospective result: failure leaves the caller's cursor
     * and held identities intact. No partial pathname becomes a cache entry. */
    struct nl_view_result *r=fs_alloc(sizeof(*r)); if(!r) return -ENOMEM;
    unsigned expansions=0; int e=walk(v,s,cwd,path,missing,r,&expansions);
    if(!e) *out=*r;
    fs_free(r); return e;
}
int nl_view_next(const struct nl_views *v,const struct security_subject *s,const struct nl_view_cursor *directory,
                  struct nl_view_iterator *position,struct nl_view_result *out)
{
    if(!v || !v->ready || !s || !directory || !position || !out) return -EINVAL;
    if(!v->ops.next) return -EOPNOTSUPP;
    uint64_t generation=v->generation->bundle.header.identity.generation;
    if(directory->generation!=generation || (position->generation && position->generation!=generation)) return -ESTALE;
    /* Walk '.' to validate both the held cursor and its current subject. */
    struct nl_view_result *held=fs_alloc(sizeof(*held)); if(!held) return -ENOMEM;
    int e=nl_view_walk(v,s,directory,"./",false,held);
    if(e) { fs_free(held); return e; }
    void *node=held->node; fs_free(held);
    char *name=fs_alloc(FS_NAME_BYTES); if(!name) return -ENOMEM;
    position->generation=generation;
    for(unsigned budget=0;budget<64;budget++) {
        struct nl_view_iterator before=*position;
        if(!position->physical_done) {
            memset(name,0,FS_NAME_BYTES); uint32_t physical=position->physical;
            e=v->ops.next(v->ops.ctx,node,&position->physical,name);
            if(e==-ENOENT) { position->physical_done=true; continue; }
            if(e) goto retry_row;
            if(position->physical<=physical || !name[0] || !nl_padded(name,FS_NAME_BYTES) ||
               path_equal(name,".") || path_equal(name,"..")) { e=-EIO; goto retry_row; }
            uint16_t units[256]; unsigned count;
            if(path_validate_name(name,units,&count)) { e=-EIO; goto retry_row; }
            char logical[FS_PATH_BYTES]; size_t n=strlen(directory->logical),m=strlen(name);
            if(m+1>=sizeof(logical)-n) { e=-ENAMETOOLONG; goto retry_row; }
            memcpy(logical,directory->logical,n+1);
            if(n>1) logical[n++]='/'; memcpy(logical+n,name,m+1);
            struct nl_record alias; e=match(v,logical,&alias); if(e<0) goto retry_row;
            if(e) { e=0; continue; } /* merged once by the alias phase */
        } else {
            const struct nl_table *t=aliases(v);
            if(position->alias>=t->count) { e=-ENOENT; break; }
            struct nl_record r; e=nl_table_record(t,position->alias++,&r); if(e) goto retry_row;
            const char *source=(const char *)r.data+64,*leaf=source;
            for(const char *p=source;*p;p++) if(*p=='/') leaf=p+1;
            size_t parent=(size_t)(leaf-source); if(parent>1) parent--;
            char path[160]={0}; memcpy(path,source,parent);
            if(!path_equal(path,directory->logical)) continue;
            size_t n=strlen(leaf); if(n>=FS_NAME_BYTES) { e=-ENAMETOOLONG; goto retry_row; }
            memcpy(name,leaf,n+1);
        }
        e=nl_view_walk(v,s,directory,name,false,out);
        if(!e) { fs_free(name); return 0; }
        if(e==-ENOENT && position->physical_done) e=-EIO; /* dangling CALI is not end-of-directory */
        if(e==-EACCES) continue;
retry_row:
        /* A failed lookup has not consumed the candidate. Retrying must
         * encounter the same damaged/missing alias instead of skipping it. */
        *position=before;
        break;
    }
    fs_free(name); return e==0 || e==-EACCES?-EAGAIN:e;
}
int nl_view_exception(const struct nl_views *v,const char *path,uint64_t key,uint64_t generation,
                      const uint8_t proof[32],struct policy_label *label)
{
    if(!v || !v->ready || !path || !proof || !label) return -EINVAL;
    const struct nl_table *t=&v->generation->bundle.tables[NL_POLICIES-NL_ALIASES];
    for(uint32_t i=0;i<t->count;i++) {
        struct nl_record r; int e=nl_table_record(t,i,&r); if(e) return e;
        const uint8_t *p=r.data;
        if(nl_u32(p+228)!=2 || !path_equal(path,(const char *)p+64)) continue;
        if(!key || key!=nl_u64(p+240) || generation!=nl_u64(p+248) || memcmp(proof,p+256,32)) return -ESTALE;
        if(label->anchor || (label->kind!=POLICY_PROGRAM && label->kind!=POLICY_SHARED && label->kind!=POLICY_CREATOR)) return -EACCES;
        label->kind=(uint8_t)nl_u32(p+224); label->uid=nl_u32(p+232); label->owner_key=key; return 0;
    }
    return 0;
}
