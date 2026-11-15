/* Kernel twin of scripts/native_layout_migrate.py (Plan.target, visit, run).
 * Every decision reads the current tree, so a run cut after any operation
 * continues by asking again. SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/abi.h>
#include "native_plan.h"
#include "native_executor.h"
#include "vfs.h"
#include <ciuki/sha256.h>

static const struct { const char *source,*target; } rules[]={
#define NL_PLAN_RULE(s,t) {s,t},
#include "native_plan.inc"
#undef NL_PLAN_RULE
};
static const struct { const char *legacy,*native; } suffixes[]={
#define NL_PLAN_SUFFIX(s,t) {s,t},
#include "native_plan.inc"
#undef NL_PLAN_SUFFIX
};
static const struct { const char *alias,*name; } shorts[]={
#define NL_PLAN_SHORT(s,t) {s,t},
#include "native_plan.inc"
#undef NL_PLAN_SHORT
};
static const char *const required[]={
#define NL_PLAN_REQUIRED(s) s,
#include "native_plan.inc"
#undef NL_PLAN_REQUIRED
};
#define RULES (sizeof(rules)/sizeof(*rules))
#define SUFFIXES (sizeof(suffixes)/sizeof(*suffixes))
static const char profiles[]="/Windows/Profiles";

static unsigned fold(unsigned char c) { return c>='A' && c<='Z' ? c+32u : c; }
/* Case-folded order of the host planner (str.casefold on ASCII names). */
static int compare(const char *a,const char *b)
{
    for(;;a++,b++) {
        unsigned x=fold((unsigned char)*a),y=fold((unsigned char)*b);
        if(x!=y) return x<y ? -1 : 1;
        if(!x) return 0;
    }
}
/* base is path or a complete-component prefix of it: the matched length. */
static size_t inside(const char *path,const char *base)
{
    size_t n=0;
    for(;base[n];n++) if(fold((unsigned char)path[n])!=fold((unsigned char)base[n])) return 0;
    return !path[n] || path[n]=='/' ? n : 0;
}
static int join(char out[NL_PLAN_PATH],const char *head,const char *tail)
{
    size_t a=strlen(head),b=strlen(tail);
    if(a+b>=NL_PLAN_PATH) return -ENAMETOOLONG;
    memmove(out+a,tail,b+1); memcpy(out,head,a); return 0;
}
/* Rule index space: static rules, bundled entries, then per account the root
 * and each nested suffix. source/target are written into the two buffers. */
/* Per account: the root, each nested suffix, then the shell's recent list
 * (<old>/Documents/recent.lst, a file, goes to <new>/Recent/recent.lst; a
 * directory of that name is ordinary user data and follows Documents). */
#define PER_ACCOUNT (2u+(unsigned)SUFFIXES)
static const char recent_old[]="/Documents/recent.lst",recent_new[]="/Recent/recent.lst";
static unsigned rule_count(const struct nl_plan *p)
{ return (unsigned)RULES+p->bundled_count+p->account_count*PER_ACCOUNT; }
/* 1 when rule i applies on the current tree, 0 when it does not, -errno. */
static int rule_live(const struct nl_plan *p,unsigned i,const char *source)
{
    if(i<RULES+p->bundled_count || (i-(unsigned)RULES-p->bundled_count)%PER_ACCOUNT!=PER_ACCOUNT-1) return 1;
    int k=p->tree.kind(p->tree.ctx,source); return k<0 ? k : k==1;
}
static int rule_at(const struct nl_plan *p,unsigned i,char source[NL_PLAN_PATH],char target[NL_PLAN_PATH])
{
    source[0]=target[0]=0;
    if(i<RULES) return join(source,rules[i].source,"") ? -ENAMETOOLONG : join(target,rules[i].target,"");
    i-=(unsigned)RULES;
    if(i<p->bundled_count) {
        const char *entry=p->bundled[i]; size_t n=inside(entry,"/Programs");
        if(!n || !entry[n]) return -EINVAL;
        int e=join(source,entry,""); return e ? e : join(target,"/CiukiOS/System/Applications",entry+n);
    }
    i-=p->bundled_count;
    const struct nl_plan_account *a=&p->accounts[i/PER_ACCOUNT]; unsigned k=i%PER_ACCOUNT;
    int e=join(source,a->old_root,!k ? "" : k==PER_ACCOUNT-1 ? recent_old : suffixes[k-1].legacy);
    return e ? e : join(target,a->new_root,!k ? "" : k==PER_ACCOUNT-1 ? recent_new : suffixes[k-1].native);
}
/* Longest rule whose source covers path; *index is rule_count() for none. */
static int best_rule(const struct nl_plan *p,const char *path,unsigned *index,size_t *matched,char *source,char *target)
{
    unsigned total=rule_count(p); *index=total; *matched=0;
    for(unsigned i=0;i<total;i++) {
        int e=rule_at(p,i,source,target); if(e) return e;
        size_t n=inside(path,source);
        if(n>*matched) { int live=rule_live(p,i,source); if(live<0) return live; if(live) { *matched=n; *index=i; } }
    }
    return *index<total ? rule_at(p,*index,source,target) : 0;
}
struct scratch { char source[NL_PLAN_PATH],target[NL_PLAN_PATH],other[NL_PLAN_PATH]; };
int nl_plan_target(const struct nl_plan *p,const char *path,char out[NL_PLAN_PATH])
{
    if(!p || !path || *path!='/' || strlen(path)>=NL_PLAN_PATH) return -ENAMETOOLONG;
    if(inside(path,"/CiukiOS")) { memcpy(out,path,strlen(path)+1); return 0; }
    struct scratch *s=fs_alloc(sizeof(*s)); if(!s) return -ENOMEM;
    unsigned index; size_t matched; int e=best_rule(p,path,&index,&matched,s->source,s->target);
    if(!e) {
        /* A directory below the profiles directory that no account, Default
         * or All Users rule claims has no owner to migrate it for. */
        size_t generic=inside(path,profiles);
        if(generic && path[generic] && matched==generic) e=-ESRCH;
        else if(index==rule_count(p)) memcpy(out,path,strlen(path)+1);
        else e=join(out,s->target,path+matched);
    }
    fs_free(s); return e;
}
/* Does anything that exists below path map elsewhere than with path? Rules
 * are prefix rewrites, so only a rule source inside path can deviate. */
static int whole(const struct nl_plan *p,const char *path,const char *target,struct scratch *s)
{
    if(inside(profiles,path)) { int k=p->tree.kind(p->tree.ctx,profiles); if(k) return k<0 ? k : 0; }
    unsigned total=rule_count(p);
    for(unsigned i=0;i<total;i++) {
        int e=rule_at(p,i,s->source,s->target); if(e) return e;
        size_t n=inside(s->source,path);
        if(!n || !s->source[n]) continue;
        if(join(s->other,target,s->source+n)) return -ENAMETOOLONG;
        if(!compare(s->other,s->target)) continue;
        int k=p->tree.kind(p->tree.ctx,s->source); if(k<0) return k;
        if(k && (k=rule_live(p,i,s->source))<0) return k;
        if(k) return 0;
    }
    return 1;
}
/* The first missing directory of path, as a MKDIR; -ENOTDIR for a file. */
static int ensure(const struct nl_plan *p,const char *path,struct nl_plan_op *op)
{
    size_t n=strlen(path); if(n>=NL_PLAN_PATH) return -ENAMETOOLONG;
    for(size_t i=1;i<=n;i++) {
        if(path[i] && path[i]!='/') continue;
        memcpy(op->source,path,i); op->source[i]=0;
        int k=p->tree.kind(p->tree.ctx,op->source); if(k<0) return k;
        if(k==1) return -ENOTDIR;
        if(!k) { op->kind=NL_PLAN_MKDIR; op->target[0]=0; return 1; }
    }
    return 0;
}
static int parent_of(const char *path,char out[NL_PLAN_PATH])
{
    size_t n=strlen(path); while(n>1 && path[n-1]!='/') n--;
    if(n>1) n--;
    memcpy(out,path,n); out[n]=0; if(!n) { out[0]='/'; out[1]=0; }
    return 0;
}
struct frame { char path[NL_PLAN_PATH],target[NL_PLAN_PATH]; char name[FS_NAME_BYTES]; struct scratch s; };
static const char *const first[]={"Programs","System","Windows"};
static bool is_first(const char *name)
{ for(unsigned i=0;i<3;i++) if(!compare(name,first[i])) return true; return false; }
/* Children in the host planner's order: at the root the bundled and system
 * objects leave first; elsewhere case-folded name order. *phase starts at 0
 * with name[0]==0. 1 found, 0 none. */
static int child(const struct nl_plan *p,const char *directory,unsigned *phase,char name[FS_NAME_BYTES],bool *dir)
{
    bool root=!directory[1];
    while(root && *phase<3) {
        const char *want=first[(*phase)++]; char probe[16]; probe[0]='/'; memcpy(probe+1,want,strlen(want)+1);
        int k=p->tree.kind(p->tree.ctx,probe); if(k<0) return k;
        if(k) { memcpy(name,want,strlen(want)+1); *dir=k==2; return 1; }
    }
    if(*phase<4) { name[0]=0; *phase=4; }
    for(;;) {
        int r=p->tree.next(p->tree.ctx,directory,name[0] ? name : (const char *)0,name,dir);
        if(r<=0) return r;
        if(!root || !is_first(name)) return 1;
    }
}
static int child_path(char out[NL_PLAN_PATH],const char *directory,const char *name)
{
    size_t n=directory[1] ? strlen(directory) : 0,k=strlen(name);
    if(n+1+k>=NL_PLAN_PATH) return -ENAMETOOLONG;
    memcpy(out,directory,n); out[n]='/'; memcpy(out+n+1,name,k+1); return 0;
}
static int visit(const struct nl_plan *p,const char *path,bool dir,struct nl_plan_op *op,unsigned depth)
{
    if(depth>64) return -FS_ELOOP;
    struct frame *f=fs_page_alloc(); if(!f) return -ENOMEM;
    int e=nl_plan_target(p,path,f->target);
    bool same=!e && !compare(path,f->target);
    if(!e && !dir) {
        if(!same) {
            int k=p->tree.kind(p->tree.ctx,f->target);
            if(k) e=k<0 ? k : -EEXIST;
            if(!e) { parent_of(f->target,f->path); e=ensure(p,f->path,op); }
            if(!e) { op->kind=NL_PLAN_MOVE; memcpy(op->source,path,strlen(path)+1); memcpy(op->target,f->target,strlen(f->target)+1); e=1; }
        }
        fs_page_free(f); return e;
    }
    if(!e && !same) {
        int k=p->tree.kind(p->tree.ctx,f->target); if(k<0) e=k;
        int w=e ? 0 : whole(p,path,f->target,&f->s); if(w<0) e=w;
        if(!e && w && !k) {
            parent_of(f->target,f->path); e=ensure(p,f->path,op);
            if(!e) { op->kind=NL_PLAN_MOVE; memcpy(op->source,path,strlen(path)+1); memcpy(op->target,f->target,strlen(f->target)+1); e=1; }
            fs_page_free(f); return e;
        }
        if(!e) e=ensure(p,f->target,op);
    }
    unsigned phase=0, seen=0; bool child_dir=false; f->name[0]=0;
    while(!e) {
        int r=child(p,path,&phase,f->name,&child_dir);
        if(r<=0) { e=r; break; }
        seen++;
        e=child_path(f->path,path,f->name);
        if(!e) e=visit(p,f->path,child_dir,op,depth+1);
    }
    if(!e && !same && !seen) { op->kind=NL_PLAN_RMDIR; memcpy(op->source,path,strlen(path)+1); op->target[0]=0; e=1; }
    fs_page_free(f); return e;
}
int nl_plan_next(const struct nl_plan *p,struct nl_plan_op *op)
{
    if(!p || !op || !p->tree.kind || !p->tree.next || p->account_count>NL_PLAN_ACCOUNTS || p->bundled_count>NL_PLAN_BUNDLED) return -EINVAL;
    memset(op,0,sizeof(*op));
    int e=visit(p,"/",true,op,0);
    for(unsigned i=0;!e && i<sizeof(required)/sizeof(*required);i++) e=ensure(p,required[i],op);
    if(e<0) return e;
    if(!e) op->kind=NL_PLAN_DONE;
    return 0;
}

/* Iterative continuation of visit(). The parent retains its last child's
 * name even when that child has moved; next() accepts an absent `after`.
 * Completed subtrees are never visited again in this start. */
struct cursor_frame {
    struct cursor_frame *parent;
    struct frame f;
    unsigned phase, stage;
    bool dir, same;
};
_Static_assert(sizeof(struct cursor_frame)<=4096,"planner frame must fit one page");
struct nl_plan_cursor { struct cursor_frame *top; unsigned depth, required; bool started; };
struct nl_plan_cursor *nl_plan_cursor_new(void)
{ struct nl_plan_cursor *c=fs_alloc(sizeof(*c)); if(c) memset(c,0,sizeof(*c)); return c; }
static void cursor_pop(struct nl_plan_cursor *c)
{ struct cursor_frame *f=c->top; c->top=f->parent; c->depth--; fs_page_free(f); }
void nl_plan_cursor_free(struct nl_plan_cursor *c)
{ if(c) { while(c->top) cursor_pop(c); fs_free(c); } }
static int cursor_push(struct nl_plan_cursor *c,const char *path,bool dir)
{
    if(c->depth>64) return -FS_ELOOP;
    struct cursor_frame *f=fs_page_alloc(); if(!f) return -ENOMEM;
    memset(f,0,sizeof(*f)); f->parent=c->top; f->dir=dir;
    memcpy(f->f.path,path,strlen(path)+1); c->top=f; c->depth++; return 0;
}
int nl_plan_cursor_next(const struct nl_plan *p,struct nl_plan_cursor *c,struct nl_plan_op *op)
{
    if(!p || !c || !op || !p->tree.kind || !p->tree.next ||
       p->account_count>NL_PLAN_ACCOUNTS || p->bundled_count>NL_PLAN_BUNDLED) return -EINVAL;
    memset(op,0,sizeof(*op));
    if(!c->started) { int e=cursor_push(c,"/",true); if(e) return e; c->started=true; }
    while(c->top) {
        struct cursor_frame *f=c->top; int e=0;
        if(f->stage==2) {
            /* A move can populate an already visited rule source, notably
             * Program Files -> Programs with a bundled entry inside it.
             * Revisit only then; ordinary native destinations never do this. */
            int k=p->tree.kind(p->tree.ctx,f->f.target); if(k<0) return k;
            bool revisit=false;
            if(k) {
                e=nl_plan_target(p,f->f.target,f->f.s.other); if(e) return e;
                revisit=compare(f->f.target,f->f.s.other)!=0;
                if(!revisit && k==2) { e=whole(p,f->f.target,f->f.target,&f->f.s); if(e<0) return e; revisit=!e; }
            }
            cursor_pop(c);
            if(revisit) {
                while(c->top) cursor_pop(c);
                e=cursor_push(c,"/",true); if(e) return e;
            }
            continue;
        }
        if(!f->stage) {
            e=nl_plan_target(p,f->f.path,f->f.target); if(e) return e;
            f->same=!compare(f->f.path,f->f.target);
            if(!f->same) {
                int k=p->tree.kind(p->tree.ctx,f->f.target); if(k<0) return k;
                if(!f->dir && k) return -EEXIST;
                int w=f->dir ? whole(p,f->f.path,f->f.target,&f->f.s) : 1; if(w<0) return w;
                if(w && !k) {
                    parent_of(f->f.target,f->f.s.other); e=ensure(p,f->f.s.other,op);
                    if(e<0) return e;
                    if(e) return 0;
                    op->kind=NL_PLAN_MOVE; memcpy(op->source,f->f.path,strlen(f->f.path)+1);
                    memcpy(op->target,f->f.target,strlen(f->f.target)+1); f->stage=2; return 0;
                }
                e=ensure(p,f->f.target,op); if(e<0) return e; if(e) return 0;
            }
            if(!f->dir) { cursor_pop(c); continue; }
            f->stage=1;
        }
        bool dir=false;
        int r=child(p,f->f.path,&f->phase,f->f.name,&dir); if(r<0) return r;
        if(r) {
            e=child_path(f->f.s.other,f->f.path,f->f.name);
            if(!e) e=cursor_push(c,f->f.s.other,dir);
            if(e) return e;
            continue;
        }
        if(!f->same) {
            /* Refuse removal unless every child actually left. */
            r=p->tree.next(p->tree.ctx,f->f.path,NULL,f->f.name,&dir);
            if(r<0) return r;
            if(!r) { op->kind=NL_PLAN_RMDIR; memcpy(op->source,f->f.path,strlen(f->f.path)+1); f->stage=2; return 0; }
        }
        cursor_pop(c);
    }
    while(c->required<sizeof(required)/sizeof(*required)) {
        int e=ensure(p,required[c->required],op); if(e<0) return e;
        if(e) return 0;
        c->required++;
    }
    op->kind=NL_PLAN_DONE; return 0;
}

/* ---- dry run: rows and blockers --------------------------------------- */
struct check { const struct nl_plan *p; struct nl_namespace *views; unsigned blocker; char *where;
    struct sha256_ctx *sha; unsigned moves; };
/* One line of the nlmove-1 dry-run report: a relocation or a merge. */
static void note(struct check *c,const char *kind,const char *source,const char *target)
{
    if(!c->sha) return;
    sha256_update(c->sha,kind,strlen(kind)); sha256_update(c->sha,"\t",1);
    sha256_update(c->sha,source,strlen(source)); sha256_update(c->sha,"\t",1);
    sha256_update(c->sha,target,strlen(target)); sha256_update(c->sha,"\n",1);
}
static int blocked(struct check *c,unsigned code,const char *path)
{
    if(!c->blocker) { c->blocker=code; memcpy(c->where,path,strlen(path)+1); }
    return 1;
}
static int row(struct check *c,const char *source,const char *target)
{
    char now[NL_NS_PATH];
    if(strlen(source)>=NL_NS_PATH || strlen(target)>=NL_NS_PATH) return blocked(c,NL_BLOCK_PATH,source);
    int e=nl_namespace_map(c->views,0,0,source,now,sizeof(now));
    if(e<0 && e!=-ENAMETOOLONG) return e;
    if(e>=0 && !compare(now,target)) return 0;
    e=nl_namespace_add(c->views,source,target,NL_NS_MACHINE,0,0,false);
    if(e==-EEXIST) return 0; /* staged by an earlier, cut run */
    if(e==-ENOSPC) return blocked(c,NL_BLOCK_TOO_MANY_VIEWS,"/");
    return e==-EINVAL ? blocked(c,NL_BLOCK_PATH,source) : e;
}
/* Another existing object that maps to the same target (two legacy spellings
 * of one native folder): 0 none, 1 a file, 2 a directory. */
static int rival(struct check *c,const char *path,const char *target,struct scratch *s)
{
    const struct nl_plan *p=c->p; unsigned total=rule_count(p); int found=0;
    char *mapped=fs_alloc(NL_PLAN_PATH); if(!mapped) return -ENOMEM;
    for(unsigned i=0;i<total && found<=0;i++) {
        int e=rule_at(p,i,s->source,s->target); if(e) { found=e; break; }
        size_t n=inside(target,s->target); if(!n) continue;
        if(join(s->other,s->source,target+n)) continue;
        if(!compare(s->other,path)) continue;
        int k=p->tree.kind(p->tree.ctx,s->other); if(k<0) { found=k; break; }
        if(!k) continue;
        e=nl_plan_target(p,s->other,mapped);
        if(!e && !compare(mapped,target)) found=k;
    }
    fs_free(mapped); return found;
}
static int check(struct check *c,const char *path,bool dir,unsigned depth)
{
    if(depth>64) return -FS_ELOOP;
    const struct nl_plan *p=c->p;
    struct frame *f=fs_page_alloc(); if(!f) return -ENOMEM;
    int e=nl_plan_target(p,path,f->target);
    if(e==-ESRCH) { fs_page_free(f); return blocked(c,NL_BLOCK_UNOWNED_PROFILE,path); }
    if(e==-ENAMETOOLONG) { fs_page_free(f); return blocked(c,NL_BLOCK_PATH,path); }
    bool same=!e && !compare(path,f->target), descend=dir;
    if(!e && !same) {
        e=row(c,path,f->target);
        int there=e ? 0 : p->tree.kind(p->tree.ctx,f->target); if(there<0) e=there;
        int other=e ? 0 : rival(c,path,f->target,&f->s); if(other<0) e=other;
        /* Nothing is overwritten: a file meets nothing, a directory merges
         * only with directories. */
        if(!e && (dir ? (there==1 || other==1) : (there || other)))
            e=blocked(c,dir ? NL_BLOCK_FILE_IN_THE_WAY : NL_BLOCK_OCCUPIED,path);
        if(!e) {
            /* A file on the way to the target (its parents must be directories). */
            struct nl_plan_op probe; parent_of(f->target,f->path);
            int r=ensure(p,f->path,&probe); if(r==-ENOTDIR) e=blocked(c,NL_BLOCK_FILE_IN_THE_WAY,path); else if(r<0) e=r;
        }
        if(!e && dir && !there && !other) {
            int w=whole(p,path,f->target,&f->s); if(w<0) e=w; else descend=!w;
        }
        if(!e) { bool moved=!dir || !descend; note(c,moved ? "move" : "merge",path,f->target); c->moves++; } /* a merged source directory is parked at the end: one relocation too */
    }
    unsigned phase=0; bool child_dir=false; f->name[0]=0;
    while(!e && descend) {
        int r=child(p,path,&phase,f->name,&child_dir);
        if(r<=0) { e=r; break; }
        if(child_path(f->path,path,f->name)) { e=blocked(c,NL_BLOCK_PATH,path); break; }
        e=check(c,f->path,child_dir,depth+1);
    }
    fs_page_free(f); return e;
}
static int survey(const struct nl_plan *p,struct nl_namespace *views,unsigned *blocker,char path[NL_PLAN_PATH],
                  struct sha256_ctx *sha,unsigned *moves)
{
    if(!p || !views || !blocker || !path || !p->tree.kind || !p->tree.next) return -EINVAL;
    struct check c={p,views,NL_BLOCK_NONE,path,sha,0}; path[0]=0;
    int e=check(&c,"/",true,0);
    char *a=fs_alloc(NL_PLAN_PATH),*b=fs_alloc(NL_PLAN_PATH);
    if(!a || !b) e=-ENOMEM;
    /* First short names of names that exist only as views, and one view per
     * bundled program entry (a re-run no longer sees the moved directory). */
    for(unsigned i=0;!e && i<sizeof(shorts)/sizeof(*shorts);i++) {
        char to[NL_NS_PATH]; int r=nl_namespace_map(views,0,0,shorts[i].name,to,sizeof(to));
        if(r<0) e=r; else e=row(&c,shorts[i].alias,to);
    }
    for(unsigned i=0;!e && i<p->bundled_count;i++) {
        e=rule_at(p,(unsigned)RULES+i,a,b);
        if(!e) e=row(&c,a,b);
    }
    if(a) fs_free(a);
    if(b) fs_free(b);
    *blocker=c.blocker; if(moves) *moves=c.moves;
    return e<0 ? e : 0;
}
int nl_plan_check(const struct nl_plan *p,struct nl_namespace *views,unsigned *blocker,char path[NL_PLAN_PATH])
{ return survey(p,views,blocker,path,0,0); }
int nl_plan_survey(const struct nl_plan *p,struct nl_namespace *views,struct nl_plan_survey *out)
{
    if(!out) return -EINVAL;
    struct sha256_ctx sha; sha256_init(&sha); sha256_update(&sha,"nlmove-1\n",9);
    for(unsigned i=0;p && i<p->account_count;i++) {
        const struct nl_plan_account *a=&p->accounts[i]; uint8_t uid[4]; fs_wr32(uid,a->uid);
        sha256_update(&sha,uid,4); note(&(struct check){.sha=&sha},"account",a->old_root,a->new_root);
    }
    for(unsigned i=0;p && i<p->bundled_count;i++) note(&(struct check){.sha=&sha},"bundled",p->bundled[i],"");
    int e=survey(p,views,&out->blocker,out->path,&sha,&out->moves);
    sha256_final(&sha,out->sha256); return e;
}
/* The layout-0 home of an object found below /CiukiOS that no journal record
 * accounts for (created during the trial): 1 with out, 0 when it has none. */
int nl_plan_source(const struct nl_plan *p,const char *path,char out[NL_PLAN_PATH])
{
    if(!p || !path || strlen(path)>=NL_PLAN_PATH) return -ENAMETOOLONG;
    for(unsigned i=0;i<p->account_count;i++) {
        const struct nl_plan_account *a=&p->accounts[i]; size_t n=inside(path,a->new_root); if(!n) continue;
        size_t best=0; const char *legacy="";
        if(!compare(path+n,recent_new)) { best=sizeof(recent_new)-1; legacy=recent_old; }
        else for(unsigned k=0;k<SUFFIXES;k++) { size_t m=inside(path+n,suffixes[k].native); if(m>best) { best=m; legacy=suffixes[k].legacy; } }
        if(join(out,a->old_root,legacy) || strlen(out)+strlen(path+n+best)>=NL_PLAN_PATH) return -ENAMETOOLONG;
        memcpy(out+strlen(out),path+n+best,strlen(path+n+best)+1); return 1;
    }
    size_t best=0; const char *source=0;
    for(unsigned i=0;i<RULES;i++) {
        if(!compare(rules[i].source,rules[i].target) || !compare(rules[i].source,profiles)) continue;
        size_t n=inside(path,rules[i].target); if(n>best) { best=n; source=rules[i].source; }
    }
    if(!source || !path[best]) return 0; /* a folder the run created is not itself moved back */
    if(join(out,source,path+best)) return -ENAMETOOLONG;
    return 1;
}

/* ---- the volume through a kernel table -------------------------------- */
struct table_tree { struct vfs_table *table; unsigned drive; };
static struct table_tree table_context;
static int table_path(const struct table_tree *t,const char *path,const char *leaf,char out[FS_PATH_BYTES])
{
    size_t n=strlen(path),k=leaf ? strlen(leaf) : 0;
    if(n+k+4>=FS_PATH_BYTES) return -ENAMETOOLONG;
    out[0]=(char)('A'+t->drive); out[1]=':'; memcpy(out+2,path,n+1);
    if(leaf) { if(n>1) out[2+n++]='/'; memcpy(out+2+n,leaf,k+1); }
    return 0;
}
static int table_kind(void *ctx,const char *path)
{
    struct table_tree *t=ctx; char *full=fs_alloc(FS_PATH_BYTES); if(!full) return -ENOMEM;
    struct fat_entry e; int r=table_path(t,path,0,full);
    if(!r) r=path[1] ? vfs_stat(t->table,full,&e) : 0;
    fs_free(full);
    if(r==-FS_ENOENT || r==-FS_ENOTDIR) return 0;
    if(r) return r;
    return !path[1] || (e.attr&FAT_ATTR_DIR) ? 2 : 1;
}
static int table_next(void *ctx,const char *directory,const char *after,char name[FS_NAME_BYTES],bool *dir)
{
    struct table_tree *t=ctx; char *full=fs_alloc(FS_PATH_BYTES),*best=fs_alloc(FS_NAME_BYTES);
    struct vfs_find *f=fs_alloc(sizeof(*f)); struct fat_entry *e=fs_alloc(sizeof(*e));
    int r=full && best && f && e ? table_path(t,directory,"*",full) : -ENOMEM; bool found=false,is_dir=false;
    if(!r) for(r=vfs_find_first(t->table,full,0x37|VFS_FIND_LFN,f,e);!r;r=vfs_find_next(t->table,f,e)) {
        if((e->attr&FAT_ATTR_VOLUME) || !compare(e->name,".") || !compare(e->name,"..")) continue;
        if(after && compare(e->name,after)<=0) continue;
        if(found && compare(e->name,best)>=0) continue;
        memcpy(best,e->name,strlen(e->name)+1); found=true; is_dir=(e->attr&FAT_ATTR_DIR)!=0;
    }
    if(r==-FS_ENOENT) r=0;
    if(!r && found) { memcpy(name,best,strlen(best)+1); *dir=is_dir; r=1; }
    if(full) fs_free(full);
    if(best) fs_free(best);
    if(f) fs_free(f);
    if(e) fs_free(e);
    return r;
}
void nl_plan_table_tree(struct nl_plan_tree *tree,struct vfs_table *table,unsigned drive)
{
    table_context=(struct table_tree){table,drive};
    *tree=(struct nl_plan_tree){&table_context,table_kind,table_next};
}
