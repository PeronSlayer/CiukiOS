/* Common component walker for detached native generations. The bridge must
 * bind its physical lookup/security hooks before this can be installed.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/abi.h>
#include <ciuki/security.h>
#include "native_views.h"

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
    int e=nl_allocation_find(&g->bundle,uid,out); if(e) return e;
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
        if(cwd->generation!=v->generation->bundle.header.identity.generation || cwd->depth>NL_VIEW_DEPTH ||
           cwd->ends[cwd->depth]>=sizeof(cwd->logical) || !nl_padded(cwd->logical,sizeof(cwd->logical))) return -ESTALE;
        for(unsigned i=0;i<=cwd->depth;i++)
            if(!cwd->nodes[i] || cwd->ends[i]>=sizeof(cwd->logical) ||
               (i && cwd->ends[i]<=cwd->ends[i-1])) return -ESTALE;
        if(strlen(cwd->logical)!=cwd->ends[cwd->depth]) return -ESTALE;
        *c=*cwd;
    } else {
        int e=v->ops.root(v->ops.ctx,&c->nodes[0]); if(e) return e;
        c->generation=v->generation->bundle.header.identity.generation;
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
