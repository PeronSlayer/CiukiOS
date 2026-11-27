/* Layout-1 view table: longest logical prefix -> physical target.
 * Decisions and sources: docs/validation/fx-layout.md.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/abi.h>
#include "native_namespace.h"
#include "path.h"
#include <ciuki/security.h>
#pragma weak security_subject_credential /* storage harnesses link no credentials */
#pragma weak security_session_profile
#pragma weak security_subject_home /* fx-instacc round 5: path-check subjects */

static const struct vfs *bound_vfs;
static unsigned bound_drive;
static const struct nl_namespace *bound;

/* Complete-component, case-insensitive prefix; returns the matched bytes of
 * path, or 0. */
static size_t prefix(const char *path,const char *base)
{
    const char *p=path;
    while(*base) {
        uint16_t a,b;
        if(!*p || path_decode(&p,&a) || path_decode(&base,&b) || path_upper(a)!=path_upper(b)) return 0;
    }
    return !*p || *p=='/' ? (size_t)(p-path) : 0;
}
static bool nested(const char *s) { for(;*s;s++) if(*s=='/') return true; return false; }
static unsigned target_kind(const char *target,unsigned scope)
{
    if(scope!=NL_NS_MACHINE) return NL_NS_DATA;
    static const struct { const char *path; unsigned kind; } rules[]={
#include "native_namespace_kinds.inc"
    };
    size_t best=0; unsigned kind=NL_NS_DATA;
    for(unsigned i=0;i<sizeof(rules)/sizeof(*rules);i++) {
        size_t k=prefix(target,rules[i].path);
        if(k>best) { best=k; kind=rules[i].kind; }
    }
    return kind;
}
static bool canonical(const char *s,bool session)
{
    if(session) {
        if(strncmp(s,"{profile}",9)) return false;
        s+=9; if(!*s) return true;
    }
    if(*s!='/' || !s[1]) return false;
    size_t n=strlen(s); if(n>=NL_NS_PATH || s[n-1]=='/') return false;
    for(const char *p=s+1;;) {
        const char *e=p; while(*e && *e!='/') e++;
        size_t k=(size_t)(e-p); char name[NL_NS_PATH]; uint16_t units[256]; unsigned count;
        if(!k || (k==1 && p[0]=='.') || (k==2 && p[0]=='.' && p[1]=='.')) return false;
        memcpy(name,p,k); name[k]=0;
        if(path_validate_name(name,units,&count)) return false;
        if(!*e) return true;
        p=e+1;
    }
}
void nl_namespace_init(struct nl_namespace *n,uint64_t generation)
{ memset(n,0,sizeof(*n)); n->generation=generation; }
static void truncate_views(struct nl_namespace *n,unsigned count)
{ n->sealed=false; while(n->count>count) { fs_free(n->views[--n->count]); n->views[n->count]=0; } }
void nl_namespace_free(struct nl_namespace *n) { if(n) truncate_views(n,0); }
int nl_namespace_add(struct nl_namespace *n,const char *source,const char *target,
                     unsigned scope,uint32_t uid,unsigned flags,bool visible)
{
    if(!n || !source || !target || scope<NL_NS_MACHINE || scope>NL_NS_SESSION || (flags&~3u)) return -EINVAL;
    if((scope==NL_NS_USER)!=(uid!=0)) return -EINVAL;
    if(!canonical(source,false) || (!(flags&NL_NS_TOMBSTONE) && !canonical(target,scope==NL_NS_SESSION))) return -EINVAL;
    if(visible && (scope!=NL_NS_MACHINE || nested(source+1))) return -EINVAL;
    if(n->count==NL_NS_VIEWS) return -ENOSPC;
    n->sealed=false; /* fx-deskspin: a new view can change other views' parent mappings */
    for(unsigned i=0;i<n->count;i++) {
        const struct nl_ns_view *v=n->views[i];
        /* One logical spelling has one owner per scope/user. */
        if(path_equal(v->source,source) && v->scope==scope && v->uid==uid) return -EEXIST;
    }
    struct nl_ns_view *v=fs_alloc(sizeof(*v)); if(!v) return -ENOMEM;
    memset(v,0,sizeof(*v)); n->views[n->count++]=v;
    memcpy(v->source,source,strlen(source)); memcpy(v->target,target,strlen(target));
    v->length=(uint16_t)strlen(source); v->scope=(uint8_t)scope; v->uid=uid;
    v->flags=(uint8_t)flags; v->visible=visible; v->kind=(uint8_t)target_kind(target,scope);
    return 0;
}
int nl_namespace_defaults(struct nl_namespace *n)
{
    static const struct { const char *source,*target; uint8_t scope,visible; } rows[]={
#include "native_namespace.inc"
    };
    for(unsigned i=0;i<sizeof(rows)/sizeof(*rows);i++) {
        int e=nl_namespace_add(n,rows[i].source,rows[i].target,rows[i].scope,0,0,rows[i].visible);
        if(e) return e;
    }
    return 0;
}
static int marker_line(struct nl_marker *m,struct nl_namespace *n)
{
    static const char header[]="CIUKI-NATIVE-LAYOUT 1";
    char *line=m->line; size_t k=m->used; line[k]=0;
    if(m->state==0) { if(k!=sizeof(header)-1 || memcmp(line,header,k)) return -EINVAL; m->state=1; return 0; }
    if(m->state!=1) return -EINVAL; /* nothing follows "end" */
    if(k==3 && !memcmp(line,"end",3)) { m->state=2; return 0; }
    if(k<8 || memcmp(line,"view\t",5)) return -EINVAL;
    char *source=line+5,*target=0;
    for(char *c=source;*c;c++) if(*c=='\t') { if(target) return -EINVAL; *c=0; target=c+1; }
    if(!target || !*target) return -EINVAL;
    return nl_namespace_add(n,source,target,NL_NS_MACHINE,0,0,false)?-EINVAL:0;
}
void nl_marker_begin(struct nl_marker *m,const struct nl_namespace *n)
{ memset(m,0,sizeof(*m)); m->initial=n->count; }
int nl_marker_feed(struct nl_marker *m,struct nl_namespace *n,const char *text,size_t bytes)
{
    if(m->state==3) return -EINVAL;
    for(size_t i=0;i<bytes;i++) {
        if(text[i]=='\n') { if(marker_line(m,n)) goto bad; m->used=0; continue; }
        if(m->used+1>=sizeof(m->line) || !text[i]) goto bad;
        m->line[m->used++]=text[i];
    }
    m->total+=bytes; if(m->total>NL_NS_MARKER_MAX) goto bad;
    return 0;
bad:
    m->state=3; truncate_views(n,m->initial); return -EINVAL;
}
int nl_marker_end(struct nl_marker *m,struct nl_namespace *n)
{
    if(m->state==2 && !m->used) return 0; /* every line terminated, "end" last */
    m->state=3; truncate_views(n,m->initial); return -EINVAL;
}
int nl_namespace_marker(struct nl_namespace *n,const char *text,size_t bytes)
{
    if(!n || !text) return -EINVAL;
    struct nl_marker m; nl_marker_begin(&m,n);
    int e=nl_marker_feed(&m,n,text,bytes);
    return e?e:nl_marker_end(&m,n);
}
int nl_namespace_join(const char *base,const char *relative,char *out,size_t capacity,bool *dot)
{
    if(!base || *base!='/' || !relative || !out || capacity<2) return -EINVAL;
    size_t len=0; const char *s=relative; bool last=false;
    if(*s!='/' && *s!='\\') {
        len=strlen(base); if(len>=capacity) return -ENAMETOOLONG;
        memcpy(out,base,len);
        while(len>1 && out[len-1]=='/') len--;
    }
    if(!len) out[len++]='/';
    while(*s) {
        while(*s=='/' || *s=='\\') s++;
        const char *start=s; while(*s && *s!='/' && *s!='\\') s++;
        size_t k=(size_t)(s-start); if(!k) break;
        last=false;
        if(k==1 && start[0]=='.') { last=true; continue; }
        if(k==2 && start[0]=='.' && start[1]=='.') {
            while(len>1 && out[len-1]!='/') len--;
            if(len>1) len--;
            last=true; continue;
        }
        if(len>1) { if(len+1>=capacity) return -ENAMETOOLONG; out[len++]='/'; }
        if(len+k>=capacity) return -ENAMETOOLONG;
        memcpy(out+len,start,k); len+=k;
    }
    out[len]=0; if(dot) *dot=last;
    return 0;
}
int nl_namespace_map(const struct nl_namespace *n,uint32_t uid,const char *profile,
                     const char *logical,char *out,size_t capacity)
{
    if(!n || !logical || *logical!='/' || !out) return -EINVAL;
    const struct nl_ns_view *best=0; size_t matched=0;
    for(unsigned i=0;i<n->count;i++) {
        const struct nl_ns_view *v=n->views[i];
        if(best && v->length<best->length) continue;
        if((v->scope==NL_NS_USER && v->uid!=uid) || (v->scope==NL_NS_SESSION && !profile)) continue;
        size_t k=prefix(logical,v->source); if(!k) continue;
        /* Equal sources: the caller's own view beats the session view, which
         * beats the machine view. */
        if(best && v->length==best->length && v->scope<=best->scope) continue;
        best=v; matched=k;
    }
    size_t rest=strlen(logical+matched),head=0;
    if(!best) matched=0;
    else if(best->flags&NL_NS_TOMBSTONE) return -EACCES;
    else if(best->scope==NL_NS_SESSION) {
        size_t p=strlen(profile),t=strlen(best->target+9);
        if(p+t+rest>=capacity) return -ENAMETOOLONG;
        memcpy(out,profile,p); memcpy(out+p,best->target+9,t); head=p+t;
    } else {
        head=strlen(best->target);
        if(head+rest>=capacity) return -ENAMETOOLONG;
        memcpy(out,best->target,head);
    }
    if(head+rest>=capacity) return -ENAMETOOLONG;
    memcpy(out+head,logical+matched,rest+1);
    return best?1:0;
}
int native_layout_map(const struct nl_namespace *n,const struct security_subject *subject,
                      const char *logical,char *out,size_t capacity)
{
    uint32_t uid=0; struct ciuki_security_profile profile; const char *home=0;
    if(subject && security_subject_credential) {
        const struct ciuki_credential *c=security_subject_credential(subject);
        if(c) {
            uid=c->uid;
            /* fx-instacc round 5 (D1): a transient path-check subject carries
             * its account's committed profile (no session); session views
             * resolve for it exactly as in that account's own session. */
            if(security_subject_home && !security_subject_home(subject,&profile)) {
                if(profile.uid==c->uid && profile.path[0]=='/' && !profile.path[sizeof(profile.path)-1]) home=profile.path;
            } else if(security_session_profile && c->session_id && !security_session_profile(c->session_id,&profile) &&
               profile.uid==c->uid && profile.path[0]=='/' && !profile.path[sizeof(profile.path)-1]) home=profile.path;
        }
    }
    return nl_namespace_map(n,uid,home,logical,out,capacity);
}
const char *nl_namespace_root_view(const struct nl_namespace *n,unsigned index)
{
    if(!n) return 0;
    for(unsigned i=0;i<n->count;i++) if(n->views[i]->visible && !index--) return n->views[i]->source+1;
    return 0;
}
const char *nl_namespace_root_target(const struct nl_namespace *n,unsigned index)
{
    if(!n) return 0;
    for(unsigned i=0;i<n->count;i++) if(n->views[i]->visible && !index--) return n->views[i]->target;
    return 0;
}
const char *nl_namespace_root_entry(const struct nl_namespace *n,unsigned index,bool exact,const char **target)
{
    if(!n) return 0;
    for(unsigned i=0;i<n->count;i++) {
        const struct nl_ns_view *v=n->views[i];
        if(v->scope!=NL_NS_MACHINE || (v->flags&NL_NS_TOMBSTONE) || nested(v->source+1)) continue;
        if(!v->visible && !(exact && v->kind==NL_NS_DATA)) continue;
        if(index--) continue;
        if(target) *target=v->target;
        return v->source+1;
    }
    return 0;
}
bool nl_namespace_root_hidden(const struct nl_namespace *n,const char *name)
{
    if(!n || !name) return false;
    for(unsigned i=0;i<n->count;i++) {
        const struct nl_ns_view *v=n->views[i];
        if(v->scope==NL_NS_MACHINE && !nested(v->source+1) && path_equal(v->source+1,name) &&
           !path_equal(v->target,v->source)) return true;
    }
    return false;
}
/* img53L: nested machine views (/Programs/<bundled entry>, a native command
 * out of /Windows/COMMAND) are children of their logical parent. A listing of
 * the physical directory that parent resolves to shows them after its own
 * entries, so readdir/FindFirst of a logical folder lists every name that
 * open/stat/exec of "<folder>/<name>" resolves (docs/validation/img53L-launch.md). */
static bool child_candidate(const struct nl_ns_view *v)
{ return v->scope!=NL_NS_USER && !(v->flags&NL_NS_TOMBSTONE) && nested(v->source+1); }
/* The view's logical parent mapped with no user or session: 0, or -1 when it
 * maps nowhere. */
static int parent_physical(const struct nl_namespace *n,const struct nl_ns_view *v,const char *leaf,char mapped[NL_NS_PATH+1])
{
    size_t k=(size_t)(leaf-1-v->source); char parent[NL_NS_PATH];
    memcpy(parent,v->source,k); parent[k]=0;
    return nl_namespace_map(n,0,0,parent,mapped,NL_NS_PATH)<0 ? -1 : 0;
}
/* A view onto its own physical spelling (a pinned anchor) is listed by the
 * directory itself. */
static bool self_anchor(const struct nl_ns_view *v,const char *leaf,const char *mapped)
{
    size_t m=strlen(mapped),l=strlen(leaf);
    if(m+1+l>=NL_NS_PATH+1 || strlen(v->target)!=m+(m>1)+l) return false;
    char self[2*NL_NS_PATH+2]; memcpy(self,mapped,m); size_t at=m; if(m>1) self[at++]='/';
    memcpy(self+at,leaf,l+1);
    return path_equal(self,v->target);
}
/* fx-deskspin: the case-folded hash of a name (path_upper per code unit, as
 * path_equal compares), so a listing entry skips the views whose leaf
 * differs without comparing the strings. 0: not computable (compare). */
static uint32_t name_hash(const char *s)
{
    uint32_t h=2166136261u;
    while(*s) {
        uint16_t c; if(path_decode(&s,&c)) return 0;
        c=path_upper(c); h=(h^(c&0xffu))*16777619u; h=(h^(uint32_t)(c>>8))*16777619u;
    }
    return h ? h : 1;
}
static const struct nl_ns_view *child_view(const struct nl_namespace *n,const char *directory,
                                           const struct nl_ns_view *v,const char *name,uint32_t hash)
{
    /* fx-deskspin: a sealed table answers from the stored parent mapping
     * (parent_state -1 also covers the pinned anchors refused below). */
    if(n->sealed && v->parent_state<0) return 0;
    if(!n->sealed && !child_candidate(v)) return 0;
    const char *leaf=v->source+v->length; while(leaf[-1]!='/') leaf--;
    if(name && n->sealed && hash && v->leaf_hash && hash!=v->leaf_hash) return 0;
    if(name && !path_equal(leaf,name)) return 0;
    if(n->sealed) return path_equal(v->parent_mapped,directory) ? v : 0;
    char mapped[NL_NS_PATH+1];
    if(parent_physical(n,v,leaf,mapped) || !path_equal(mapped,directory)) return 0;
    return self_anchor(v,leaf,mapped) ? 0 : v;
}
void nl_namespace_seal(struct nl_namespace *n)
{
    if(!n) return;
    n->sealed=false;
    for(unsigned i=0;i<n->count;i++) {
        struct nl_ns_view *v=n->views[i];
        v->parent_state=-1; v->parent_mapped[0]=0; v->repeated=false; v->leaf_hash=0;
        if(!child_candidate(v)) continue;
        const char *leaf=v->source+v->length; while(leaf[-1]!='/') leaf--;
        char mapped[NL_NS_PATH+1];
        if(parent_physical(n,v,leaf,mapped) || self_anchor(v,leaf,mapped)) continue;
        memcpy(v->parent_mapped,mapped,strlen(mapped)+1); v->parent_state=1; v->leaf_hash=name_hash(leaf);
        /* Two spellings of one folder (/System/Update and the anchor's
         * /CiukiOS/System/Update) list the name once: the first machine view
         * of that parent and leaf (nl_namespace_child_view). */
        for(unsigned j=0;j<i && v->scope==NL_NS_MACHINE && !v->repeated;j++) {
            const struct nl_ns_view *w=n->views[j];
            if(w->scope!=NL_NS_MACHINE || w->parent_state!=1) continue;
            const char *other=w->source+w->length; while(other[-1]!='/') other--;
            v->repeated=path_equal(other,leaf) && path_equal(w->parent_mapped,v->parent_mapped);
        }
    }
    n->sealed=true;
}
const char *nl_namespace_child_view(const struct nl_namespace *n,const char *directory,unsigned index,const char **target)
{
    if(!n || !directory || *directory!='/') return 0;
    for(unsigned i=0;i<n->count;i++) {
        const struct nl_ns_view *v;
        if(n->sealed) {
            /* fx-deskspin: the duplicate spelling was found once, by the seal. */
            v=n->views[i];
            if(v->parent_state!=1 || v->scope!=NL_NS_MACHINE || v->repeated || !path_equal(v->parent_mapped,directory)) continue;
            if(index--) continue;
        } else {
            v=child_view(n,directory,n->views[i],0,0);
            if(!v || v->scope!=NL_NS_MACHINE) continue;
            const char *leaf=v->source+v->length; while(leaf[-1]!='/') leaf--;
            /* Two spellings of one folder (/System/Update and the anchor's
             * /CiukiOS/System/Update) list the name once: the first view. */
            bool repeated=false;
            for(unsigned j=0;j<i && !repeated;j++)
                repeated=n->views[j]->scope==NL_NS_MACHINE && child_view(n,directory,n->views[j],leaf,0)!=0;
            if(repeated || index--) continue;
        }
        const char *leaf=v->source+v->length; while(leaf[-1]!='/') leaf--;
        if(target) *target=v->target;
        return leaf;
    }
    return 0;
}
bool nl_namespace_child_hidden(const struct nl_namespace *n,const char *directory,const char *name)
{
    if(!n || !directory || *directory!='/' || !name) return false;
    uint32_t hash=n->sealed ? name_hash(name) : 0;
    for(unsigned i=0;i<n->count;i++)
        if(n->views[i]->scope==NL_NS_MACHINE && child_view(n,directory,n->views[i],name,hash)) return true;
    return false;
}
unsigned nl_namespace_entry_kind(const struct nl_namespace *n,const char *directory,const char *name)
{
    if(!n || !directory || !name) return 0;
    unsigned kind=0; bool root=path_equal(directory,"/");
    uint32_t hash=!root && n->sealed ? name_hash(name) : 0;
    for(unsigned i=0;i<n->count;i++) {
        const struct nl_ns_view *v=n->views[i];
        if(v->flags&NL_NS_TOMBSTONE) continue;
        bool match=root ? !nested(v->source+1) && path_equal(v->source+1,name) : child_view(n,directory,v,name,hash)!=0;
        if(!match) continue;
        /* A session override wins conservatively even without a current
         * profile: its physical placeholder is still a link for walkers. */
        if(v->kind==NL_NS_DATA) return NL_NS_DATA;
        kind=v->kind;
    }
    return kind;
}
int native_layout_bind(struct vfs *v,unsigned drive,const struct nl_namespace *n)
{
    if(!v || drive>=26 || !n || !n->generation || !n->count) return -EINVAL;
    if(bound) return -EBUSY;
    bound_vfs=v; bound_drive=drive; bound=n;
    return 0;
}
void native_layout_unbind(struct vfs *v)
{ if(bound_vfs==v) { bound=0; bound_vfs=0; } }
const struct nl_namespace *native_layout_views(const struct vfs *v,unsigned drive)
{ return bound && v==bound_vfs && drive==bound_drive ? bound : 0; }
bool native_layout_active(void) { return bound!=0; }
