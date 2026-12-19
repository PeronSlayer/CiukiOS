/* Included by registry.c to use its exact tree/accounting primitives.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "driver_pack.h"
#include "../../sdk/private/system_ansi.h"
#include <errno.h>
#include <stdio.h>
#define WR_NDP_CLAIMS 4096u
struct driver_claim {
    uint32_t version,size;
    struct ndp_reg_object object;
    uint8_t owner[32];
};
_Static_assert(sizeof(struct driver_claim)==244,"private hive ownership record");
static int driver_zero(const void *p,size_t n)
{ const uint8_t *v=p;for(size_t i=0;i<n;i++) if(v[i]) return 0;return 1; }
static int driver_object(const struct ndp_reg_object *o)
{
    if(!o || (o->root!=NDP_HKLM && o->root!=NDP_HKCU) ||
       (o->root==NDP_HKCU?!o->uid:o->uid!=0) ||
       (o->kind!=NDP_OBJECT_KEY && o->kind!=NDP_OBJECT_VALUE) ||
       !ciuki_reg_ansi_name(o->key,sizeof(o->key)) || !ciuki_reg_ansi_name(o->name,sizeof(o->name)) ||
       (o->kind==NDP_OBJECT_KEY && o->name[0])) return 0;
    if(!o->key[0]) return 1;
    size_t n=0;
    for(const char *p=o->key;*p;p++) {
        if(*p=='\\') { if(!n) return 0;n=0; }
        else {
            /* as ndp_registry_path: '/' separates private views */
            if(*p=='/' ||
               (*p=='.' && !n && (!p[1] || p[1]=='.' || p[1]=='\\'))) return 0;
            n++;
        }
    }
    return n!=0;
}
static int driver_same(const struct ndp_reg_object *a,const struct ndp_reg_object *b)
{ return a->root==b->root && a->uid==b->uid && a->kind==b->kind && ciuki_reg_compare(a->key,1,b->key,1,0) && ciuki_reg_compare(a->name,1,b->name,1,0); }
static struct wr_key *driver_lookup(struct wr_server *s,struct wr_key *root,const char *path,int create,int *error)
{
    char part[128],utf8[384];struct wr_key *k=root;
    while(k && *path) {
        const char *end=strchr(path,'\\');size_t n=end?(size_t)(end-path):strlen(path);
        if(!n || n>=sizeof(part)) return NULL;
        memcpy(part,path,n);part[n]=0;
        if(!ciuki_reg_name_convert(part,0,utf8,sizeof(utf8))) { *error=-EILSEQ;return NULL; }
        struct wr_key *child=wr_child(s,k,utf8);
        if(!child && create) child=wr_add_key(s,k,utf8,k->hive);
        k=child;if(!end) break;path=end+1;
    }
    return k;
}
static struct wr_key *driver_walk(struct wr_server *s,struct wr_key *root,const char *path,int create)
{ int error=0;return driver_lookup(s,root,path,create,&error); }
static struct wr_key *driver_branch(struct wr_server *s,struct wr_key *k)
{
    if(!k || WR_FILE_HIVE(k->hive) || !WR_PERSISTENT(k->hive)) return NULL;
    if(!k->hive) return s->roots[0];
    while(k->parent && k->parent->parent) k=k->parent;
    return k->parent?k:NULL;
}
static struct wr_key *driver_metadata(struct wr_server *s,struct wr_key *root,int create)
{ return driver_walk(s,root,WR_RESERVED_DRIVER_PACKS "\\Ownership",create); }
static int driver_claim_read(const struct wr_value *v,struct driver_claim *c)
{
    if(v->type!=NDP_BINARY || v->bytes!=sizeof(*c) || strlen(v->name)!=8) return -EIO;
    uint32_t id=0;
    for(unsigned i=0;i<8;i++) {
        unsigned char d=(unsigned char)v->name[i];
        if(d>='0' && d<='9') d=(unsigned char)(d-'0');
        else if(d>='a' && d<='f') d=(unsigned char)(d-'a'+10);
        else return -EIO;
        id=id*16+d;
    }
    if(id>WR_NDP_CLAIMS) return -EIO;
    memcpy(c,v->data,sizeof(*c));
    return c->version==1 && c->size==sizeof(*c) && driver_object(&c->object) &&
           (c->object.kind!=NDP_OBJECT_KEY || c->object.key[0]) && !driver_zero(c->owner,32)?0:-EIO;
}
static int driver_relative(const struct wr_key *,const struct wr_key *,char [128]);
/* Ordinary writes relinquish ownership even if the value bytes do not change.
 * Claim metadata is in the SAME hive commit as the mutation. Validate before
 * unlinking anything; this path never allocates and cannot partially fail. */
static int driver_disown(struct wr_server *s,struct wr_key *k,const char *name,int tree)
{
    if(!s->ownership_active || wr_reserved_key(k)) return 0;
    struct wr_key *root=driver_branch(s,k),*meta=root?driver_metadata(s,root,0):NULL;
    if(!meta) return 0;
    /* Retain native components, not an ACP re-encoding: e.g. Kelvin sign
     * and long s can alias an ACP name but are not representable in CP1252.
     * Only a path within the maximum declared component count can match. */
    const struct wr_key *parts[128];unsigned depth=0;
    for(struct wr_key *at=k;at!=root;at=at->parent) {
        if(!at || depth==128) return 0;parts[depth++]=at;
    }
    unsigned n=0;struct driver_claim c;
    for(struct wr_value *v=meta->values;v;v=v->next) if(++n>WR_NDP_CLAIMS || driver_claim_read(v,&c)) return -EIO;
    int removed=0;struct wr_value **at=&meta->values;
    while(*at) {
        struct wr_value *v=*at;(void)driver_claim_read(v,&c);
        int match=1;const char *path=c.object.key;
        for(unsigned i=depth;i;i--) {
            const char *end=strchr(path,'\\');size_t len=end?(size_t)(end-path):strlen(path);
            char component[128];memcpy(component,path,len);component[len]=0;
            if(!ciuki_reg_compare(component,1,parts[i-1]->name,0,0) || (!end && i>1)) { match=0;break; }
            path=end?end+1:path+len;
        }
        if(!tree) match=match && !*path && c.object.kind==NDP_OBJECT_VALUE && ciuki_reg_compare(c.object.name,1,name,0,0);
        if(!match) { at=&v->next;continue; }
        *at=v->next;struct wr_hive *h=wr_hive_at(s,meta->hive);if(h) h->text-=value_cost(v);
        v->next=NULL;free_values(v);removed=1;
    }
    if(removed) dirty(s,meta->hive);
    return removed;
}
static struct wr_key *driver_root(const struct wr_ndp_view *v,const struct ndp_reg_object *o)
{
    for(unsigned i=0;i<v->count;i++) if(v->roots[i].root==o->root && v->roots[i].uid==o->uid) return v->roots[i].key;
    return NULL;
}
static int driver_owner(struct wr_server *s,struct wr_key *root,const struct ndp_reg_object *o,uint8_t owner[32])
{
    struct wr_key *meta=driver_metadata(s,root,0);memset(owner,0,32);if(!meta) return 0;
    unsigned n=0;int found=0;
    for(struct wr_value *v=meta->values;v;v=v->next) {
        struct driver_claim c;if(++n>WR_NDP_CLAIMS || driver_claim_read(v,&c)) return -EIO;
        if(driver_same(&c.object,o)) { if(found++) return -EIO;memcpy(owner,c.owner,32); }
    }
    return 0;
}
/* fx-ndis round 15 (lead decision 4): values up to NDP_VALUE_MAX, in the
 * caller's buffer. */
static int driver_read(void *ctx,const struct ndp_reg_object *o,struct ndp_reg_state *out,uint8_t *buffer)
{
    struct wr_ndp_view *v=ctx;memset(out,0,sizeof(*out));
    if(!buffer) return -EINVAL;
    if(!driver_object(o)) return -EINVAL;
    struct wr_key *root=driver_root(v,o);if(!root || root->deleted) return -EACCES;
    int lookup=0;struct wr_key *k=driver_lookup(v->server,root,o->key,0,&lookup);if(lookup) return lookup;
    if(!k) return 0;
    if(k->hive!=root->hive || wr_reserved_key(k) || wr_key_policy(v->server,k,0)) return -EACCES;
    if(o->kind==NDP_OBJECT_KEY) out->present=1;
    else {
        char utf8[192];if(!ciuki_reg_name_convert(o->name,0,utf8,sizeof(utf8))) return -EILSEQ;
        struct wr_value *data=value(k,utf8);if(!data) return 0;
        out->type=data->type;
        if(data->type==NDP_STRING || data->type==NDP_EXPAND_STRING || data->type==NDP_MULTI_STRING) {
            if(data->bytes<2 || data->bytes%2 || data->data[data->bytes-1] || data->data[data->bytes-2]) return -EILSEQ;
            size_t produced,required;
            enum ciuki_ansi_result e=ciuki_ansi_from_utf16(ciuki_system_ansi_page(),data->data,data->bytes/2,
                                                         buffer,NDP_VALUE_MAX,&produced,&required);
            if(e!=CIUKI_ANSI_OK) { memset(out,0,sizeof(*out));return e==CIUKI_ANSI_SHORT?-E2BIG:-EILSEQ; }
            out->bytes=(uint32_t)produced;
        } else {
            if(data->bytes>NDP_VALUE_MAX) return -E2BIG;
            if(!ndp_value_valid(data->type,data->data,data->bytes)) return -EOPNOTSUPP;
            out->bytes=data->bytes;if(data->bytes) memcpy(buffer,data->data,data->bytes);
        }
        out->data=buffer;
        if(!ndp_value_valid(out->type,buffer,out->bytes)) { memset(out,0,sizeof(*out));return -EILSEQ; }
        out->present=1;
    }
    int e=driver_owner(v->server,root,o,out->owner);if(e) memset(out,0,sizeof(*out));return e;
}
static int driver_relative(const struct wr_key *k,const struct wr_key *root,char out[128])
{
    const struct wr_key *parts[128];unsigned n=0;size_t length=0;
    for(;k && k!=root;k=k->parent) {
        char ansi[128];if(n==128 || !ciuki_reg_name_convert(k->name,1,ansi,sizeof(ansi))) return -EILSEQ;
        size_t len=strlen(ansi);if(length+len+(n!=0)>=128) return -ENAMETOOLONG;
        parts[n++]=k;length+=len+(n>1);
    }
    if(k!=root) return -EINVAL;
    size_t at=0;while(n) { char name[128];if(!ciuki_reg_name_convert(parts[--n]->name,1,name,sizeof(name))) return -EILSEQ;size_t len=strlen(name);memcpy(out+at,name,len);at+=len;if(n) out[at++]='\\'; }
    out[at]=0;return 0;
}
static int driver_enumerate(void *ctx,const struct ndp_reg_object *o,unsigned index,struct ndp_reg_object *out)
{
    struct wr_ndp_view *v=ctx;
    if(!driver_object(o) || index>NDP_REG_RECORD_MAX/sizeof(struct ndp_reg_change)) return -EINVAL;   /* round 15: the plan bound */
    struct wr_key *root=driver_root(v,o);if(!root) return -EACCES;
    int lookup=0;struct wr_key *below=driver_lookup(v->server,root,o->key,0,&lookup);if(lookup) return lookup;if(!below) return 0;
    if(wr_reserved_key(below)) return -EACCES;
    unsigned at=0;
    for(struct wr_key *k=v->server->keys;k;k=k->next) if(!k->deleted && descendant(k,below)) {
        if(k->hive!=root->hive) return -EACCES; /* client-loaded hive is a different participant */
        if(wr_reserved_key(k) && wr_reserved_key(k->parent)) continue;
        struct ndp_reg_object item={.root=o->root,.uid=o->uid,.kind=NDP_OBJECT_KEY};
        int e=driver_relative(k,root,item.key);if(e) return e;
        if(at++==index) { *out=item;return 1; }
        if(wr_reserved_key(k)) continue; /* opaque shared infrastructure */
        for(struct wr_value *val=k->values;val;val=val->next) {
            char name[64];if(!ciuki_reg_name_convert(val->name,1,name,sizeof(name)) || !ciuki_reg_ansi_name(name,sizeof(name))) return -EILSEQ;
            if(at++==index) { item.kind=NDP_OBJECT_VALUE;strcpy(item.name,name);*out=item;return 1; }
        }
    }
    return 0;
}
static int driver_set_owner(struct wr_ndp_view *v,struct wr_key *root,const struct ndp_reg_object *o,const uint8_t who[32])
{
    struct wr_key *meta=driver_metadata(v->server,root,0);
    if(!meta && driver_zero(who,32)) return 0;
    if(!meta) meta=driver_metadata(v->server,root,1);if(!meta) return -ENOMEM;
    struct wr_value *found=NULL;unsigned n=0;
    for(struct wr_value *val=meta->values;val;val=val->next) {
        struct driver_claim c;if(++n>WR_NDP_CLAIMS || driver_claim_read(val,&c)) return -EIO;
        if(driver_same(&c.object,o)) { if(found) return -EIO;found=val; }
    }
    if(driver_zero(who,32)) {
        if(found) { uint32_t e=wr_remove_value(v->server,meta,found->name);if(e) return -EIO; }
        return 0;
    }
    if(!found && n==WR_NDP_CLAIMS) return -E2BIG;
    char name[16];if(found) strcpy(name,found->name);
    else for(unsigned i=0;i<=WR_NDP_CLAIMS;i++) { snprintf(name,sizeof(name),"%08x",i);if(!value(meta,name)) break; }
    struct driver_claim c={.version=1,.size=sizeof(c)};c.object.root=o->root;c.object.uid=o->uid;c.object.kind=o->kind;
    strcpy(c.object.key,o->key);strcpy(c.object.name,o->name);memcpy(c.owner,who,32);
    uint32_t e=wr_put(v->server,meta,name,NDP_BINARY,&c,sizeof(c));return e==8?-ENOMEM:e?-EIO:0;
}
static int driver_exchange_inner(void *ctx,const struct ndp_reg_object *o,const struct ndp_reg_state *from,const struct ndp_reg_state *to)
{
    if(!driver_object(o) || !from || !to || to->present>1 || to->bytes>NDP_VALUE_MAX || (to->bytes && !to->data) ||
       (o->kind==NDP_OBJECT_KEY && !o->key[0] &&
        (!to->present || !driver_zero(to->owner,32))) ||
       (!to->present && (to->type || to->bytes || !driver_zero(to->owner,32))) ||
       (to->present && o->kind==NDP_OBJECT_KEY && (to->type || to->bytes)) ||
       (to->present && o->kind==NDP_OBJECT_VALUE &&
        !ndp_value_valid(to->type,to->data,to->bytes))) return -EINVAL;
    struct wr_ndp_view *v=ctx;struct ndp_reg_state live;
    uint8_t *buffer=malloc(NDP_VALUE_MAX);if(!buffer) return -ENOMEM;
    int e=driver_read(ctx,o,&live,buffer);
    if(!e && (live.present!=from->present || live.type!=from->type || live.bytes!=from->bytes ||
              (live.bytes && memcmp(live.data,from->data,live.bytes)) || memcmp(live.owner,from->owner,32))) e=-ESTALE;
    free(buffer);if(e) return e;
    /* Only a detached stage may mutate. Live io is read/enumerate only. */
    if(v->server->ownership_active) return -EACCES;
    struct wr_key *root=driver_root(v,o),*k=driver_walk(v->server,root,o->key,0);
    if(to->present) {
        if(!k) {
            char parent[128];strcpy(parent,o->key);char *slash=strrchr(parent,'\\');
            struct wr_key *p=root;const char *name=parent;
            if(slash) { *slash=0;p=driver_walk(v->server,root,parent,0);name=slash+1; }
            if(!p || o->kind!=NDP_OBJECT_KEY) return -ENOENT;
            char utf8[384];if(!ciuki_reg_name_convert(name,0,utf8,sizeof(utf8))) return -EILSEQ;
            struct wr_key prospective={.parent=p,.name=utf8,.hive=p->hive};
            if(wr_key_policy(v->server,&prospective,2)) return -EACCES;
            k=wr_add_key(v->server,p,utf8,p->hive);if(!k) return -ENOMEM;
        }
        if(wr_key_policy(v->server,k,2)) return -EACCES;
        if(o->kind==NDP_OBJECT_VALUE) {
            uint8_t *wide=NULL;const void *bytes=to->data;uint32_t n=to->bytes;
            if(to->type==NDP_STRING || to->type==NDP_EXPAND_STRING || to->type==NDP_MULTI_STRING) {
                size_t produced,required;
                wide=malloc(2u*n+2u);if(!wide) return -ENOMEM;
                if(ciuki_ansi_to_utf16(ciuki_system_ansi_page(),to->data,n,wide,2u*n+2u,&produced,&required)!=CIUKI_ANSI_OK) { free(wide);return -EILSEQ; }
                bytes=wide;n=(uint32_t)produced;
            }
            char utf8[192];if(!ciuki_reg_name_convert(o->name,0,utf8,sizeof(utf8))) { free(wide);return -EILSEQ; }
            uint32_t r=wr_put(v->server,k,utf8,to->type,bytes,n);free(wide);if(r) return r==8?-ENOMEM:-EIO;
        }
    } else if(k) {
        if(wr_key_policy(v->server,k,o->kind==NDP_OBJECT_VALUE?2:0x10000)) return -EACCES;
        if(o->kind==NDP_OBJECT_VALUE) {
            char utf8[192];if(!ciuki_reg_name_convert(o->name,0,utf8,sizeof(utf8))) return -EILSEQ;
            uint32_t r=wr_remove_value(v->server,k,utf8);if(r && r!=2) return -EIO;
        }
        else {
            if(k->values) return -ENOTEMPTY;
            for(struct wr_key *c=v->server->keys;c;c=c->next) if(!c->deleted && c->parent==k) return -ENOTEMPTY;
            struct wr_hive *h=wr_hive_at(v->server,k->hive);h->text-=key_path_size(k)+3;k->deleted=1;dirty(v->server,k->hive);changed(v->server);
        }
    }
    return driver_set_owner(v,root,o,to->owner);
}
static int driver_exchange(void *ctx,const struct ndp_reg_object *o,const struct ndp_reg_state *from,const struct ndp_reg_state *to)
{
    struct wr_ndp_view *v=ctx;if(!v->failure) return -EACCES;
    if(*v->failure) return *v->failure;
    int e=driver_exchange_inner(ctx,o,from,to);
    /* ENOTEMPTY is checked before mutation; undo intentionally follows it
     * with a compare/exchange that relinquishes our parent claim. */
    if(e && e!=-ENOTEMPTY) *v->failure=e;
    return e;
}
int wr_ndp_io(struct wr_ndp_view *v,struct ndp_reg_io *io)
{
    if(!v || !v->server || !io || !v->count || v->count>WR_NDP_ROOTS) return -EINVAL;
    for(unsigned i=0;i<v->count;i++) {
        const struct wr_ndp_root *r=&v->roots[i];
        if(!r->key || r->key->deleted || (r->root!=NDP_HKLM && r->root!=NDP_HKCU) ||
           (r->root==NDP_HKLM?r->uid!=0 || r->key!=v->server->roots[0]:!r->uid || r->key->hive==0) ||
           WR_FILE_HIVE(r->key->hive) || !WR_PERSISTENT(r->key->hive) ||
           (r->root==NDP_HKCU && driver_branch(v->server,r->key)!=r->key)) return -EINVAL;
        for(unsigned j=0;j<i;j++) if(r->root==v->roots[j].root && r->uid==v->roots[j].uid) return -EINVAL;
    }
    *io=(struct ndp_reg_io){v,driver_read,driver_enumerate,v->server->ownership_active || !v->failure?NULL:driver_exchange};return 0;
}
struct driver_copy { struct wr_key *live,*copy; };
struct wr_ndp_batch {
    struct wr_ndp_view view,original;
    struct wr_server shadow;
    struct driver_copy *map;
    size_t count;
    size_t allocated;
    uint64_t mutation;
    int published;
    int failed;
};
static struct wr_key *driver_copy_of(const struct wr_ndp_batch *b,const struct wr_key *live)
{ for(size_t i=0;i<b->count;i++) if(b->map[i].live==live) return b->map[i].copy;return (struct wr_key *)live; }
static struct wr_key *driver_live_of(const struct wr_ndp_batch *b,const struct wr_key *copy)
{ for(size_t i=0;i<b->count;i++) if(b->map[i].copy==copy) return b->map[i].live;return (struct wr_key *)copy; }
static int driver_affected(const struct wr_ndp_view *v,unsigned hive)
{ for(unsigned i=0;i<v->count;i++) if(v->roots[i].key->hive==hive) return 1;return 0; }
int wr_ndp_stage(const struct wr_ndp_view *v,struct wr_ndp_batch **out,struct ndp_reg_io *io)
{
    if(!out || !io) return -EINVAL;*out=NULL;
    struct ndp_reg_io check;int e=wr_ndp_io((struct wr_ndp_view *)v,&check);if(e) return e;
    if(!v->server->ownership_active || v->server->mutation==UINT64_MAX) return -ESTALE;
    struct wr_ndp_batch *b=calloc(1,sizeof(*b));if(!b) return -ENOMEM;
    b->original=*v;b->view=*v;b->view.server=&b->shadow;b->mutation=v->server->mutation;
    b->view.failure=&b->failed;
    b->allocated=sizeof(*b);
    b->shadow.now=v->server->now;
    b->shadow.secured=v->server->secured;b->shadow.subject=v->server->subject;
    memcpy(b->shadow.user_branch,v->server->user_branch,sizeof(b->shadow.user_branch));
    b->shadow.mount_count=v->server->mount_count;
    if(b->shadow.mount_count) {
        if(b->shadow.mount_count>(3u*W32R_TEXT-b->allocated)/sizeof(*b->shadow.mounts)) { wr_ndp_drop(b);return -E2BIG; }
        b->allocated+=b->shadow.mount_count*sizeof(*b->shadow.mounts);
        b->shadow.mounts=calloc(b->shadow.mount_count,sizeof(*b->shadow.mounts));if(!b->shadow.mounts) { wr_ndp_drop(b);return -ENOMEM; }
    }
    for(unsigned i=0;i<v->count;i++) {
        unsigned h=v->roots[i].key->hive;
        if(h>=WR_HIVE_MOUNT) b->shadow.mounts[h-WR_HIVE_MOUNT].used=1;
    }
    /* Clone live keys, including deleted keys retained by open handles, and
     * the affected mounts' stash. Parent links are fixed in a second pass. */
    struct wr_key **tail=&b->shadow.keys;
    for(unsigned list=0;list<=v->server->mount_count;list++) {
        struct wr_key *k=list?v->server->mounts[list-1].stash:v->server->keys;
        for(;k;k=k->next) if(driver_affected(v,k->hive)) {
            size_t cost=sizeof(struct driver_copy)+sizeof(struct wr_key)+strlen(k->name)+1;
            for(struct wr_value *val=k->values;val;val=val->next) {
                size_t value_bytes=sizeof(*val)+strlen(val->name)+1+(val->bytes?val->bytes:1);
                if(value_bytes>3u*W32R_TEXT || cost>3u*W32R_TEXT-value_bytes) { e=-E2BIG;goto fail; }cost+=value_bytes;
            }
            if(cost>3u*W32R_TEXT-b->allocated) { e=-E2BIG;goto fail; }b->allocated+=cost;
            struct driver_copy *map=realloc(b->map,(b->count+1)*sizeof(*map));if(!map) { e=-ENOMEM;goto fail; }b->map=map;
            struct wr_key *copy=calloc(1,sizeof(*copy));if(!copy) { e=-ENOMEM;goto fail; }
            *tail=copy;tail=&copy->next;copy->name=strdup(k->name);if(!copy->name) { e=-ENOMEM;goto fail; }
            copy->parent=k->parent;copy->hive=k->hive;copy->deleted=k->deleted;
            struct wr_value **vt=&copy->values;
            for(struct wr_value *value_=k->values;value_;value_=value_->next) {
                struct wr_value *c=calloc(1,sizeof(*c));if(!c) { e=-ENOMEM;goto fail; }*vt=c;vt=&c->next;
                c->name=strdup(value_->name);c->data=malloc(value_->bytes?value_->bytes:1);
                if(!c->name || !c->data) { e=-ENOMEM;goto fail; }
                c->type=value_->type;c->bytes=value_->bytes;if(c->bytes) memcpy(c->data,value_->data,c->bytes);
            }
            b->map[b->count++]=(struct driver_copy){k,copy};
        }
    }
    for(size_t i=0;i<b->count;i++) b->map[i].copy->parent=driver_copy_of(b,b->map[i].copy->parent);
    for(unsigned i=0;i<4;i++) b->shadow.roots[i]=driver_copy_of(b,v->server->roots[i]);
    for(unsigned i=0;i<v->count;i++) {
        b->view.roots[i].key=driver_copy_of(b,v->roots[i].key);unsigned h=v->roots[i].key->hive;
        *wr_hive_at(&b->shadow,h)=*wr_hive_at(v->server,h);
    }
    e=wr_ndp_io(&b->view,io);if(e) goto fail;*out=b;return 0;
fail:
    wr_ndp_drop(b);return e;
}
int wr_ndp_publish(void *ctx,struct wr_server *s)
{
    struct wr_ndp_batch *b=ctx;
    if(!b || b->published || b->original.server!=s || b->mutation!=s->mutation || s->mutation==UINT64_MAX) return -ESTALE;
    if(b->failed) return b->failed;
    /* Same serialized request: no profile load/unload may intervene. */
    for(unsigned i=0;i<b->original.count;i++) if(b->original.roots[i].key->deleted ||
        driver_copy_of(b,b->original.roots[i].key)!=b->view.roots[i].key) return -ESTALE;
    for(size_t i=0;i<b->count;i++) {
        struct wr_key *live=b->map[i].live,*copy=b->map[i].copy;
        struct wr_value *old=live->values;live->values=copy->values;copy->values=old;live->deleted=copy->deleted;
    }
    struct wr_key **at=&b->shadow.keys,**tail=&s->keys;while(*tail) tail=&(*tail)->next;
    while(*at) {
        struct wr_key *k=*at;
        if(driver_live_of(b,k)!=k) { at=&k->next;continue; }
        *at=k->next;k->next=NULL;k->parent=driver_live_of(b,k->parent);*tail=k;tail=&k->next;
    }
    for(unsigned i=0;i<b->view.count;i++) {
        unsigned h=b->view.roots[i].key->hive;
        struct wr_hive *live=wr_hive_at(s,h),*copy=wr_hive_at(&b->shadow,h);
        live->text=copy->text;
        if(copy->dirty) { if(!live->dirty) live->dirty_since=s->now;live->dirty=1; }
    }
    changed(s);b->published=1;collect_deleted(s);return 0;
}
void wr_ndp_drop(struct wr_ndp_batch *b)
{
    if(!b) return;
    /* fx-ndis round 13: a capture view's helper handles. */
    while(b->shadow.handles) { struct wr_handle *h=b->shadow.handles;b->shadow.handles=h->next;free(h); }
    while(b->shadow.keys) { struct wr_key *k=b->shadow.keys;b->shadow.keys=k->next;free_values(k->values);free(k->name);free(k); }
    free(b->shadow.mounts);free(b->map);free(b);
}
/* fx-ndis round 13 (co-installer capture). A detached batch is never
 * published: it is the helper process's registry (view) or what SetupAPI's
 * default handlers alone produce (reference). */
struct wr_server *wr_ndp_batch_server(struct wr_ndp_batch *b) { return b?&b->shadow:NULL; }
/* A capture batch outlives the request that staged it: the helper's
 * requests arrive later, after other clients' requests may have switched
 * the live profile (select_profile frees the primary HKEY_USERS tree and
 * installs a new root). Only the roots of unaffected hives are shared with
 * the live tree after wr_ndp_stage (the mounted user branches hang from the
 * live HKEY_USERS root), so the batch gets its own empty HKEY_USERS root,
 * HKCC/HKDD become absent, the live map is dropped and the batch can never
 * be published. Call in the staging request. */
int wr_ndp_detach(struct wr_ndp_batch *b)
{
    if(!b || b->published || !b->original.server || !b->original.server->secured) return -EINVAL;
    struct wr_server *live=b->original.server;struct wr_key *users=NULL,*live_users=live->roots[1];
    /* The helper process may still hold handle ids of the live server
     * (opened before it joined; ntdll caches opens): the batch numbers its
     * own handles in a disjoint range, so such an id is never another key
     * of the batch (resolve answers ERROR_INVALID_HANDLE). The secured
     * server numbers handles upward from 1 (wr_new_id). */
    if(live->next_id>=WR_NDP_DETACHED_IDS-0x10000000u) return -EOVERFLOW;
    b->shadow.next_id=WR_NDP_DETACHED_IDS;
    for(unsigned i=0;i<4;i++) {
        if(!live->roots[i] || driver_copy_of(b,live->roots[i])!=live->roots[i]) continue; /* copied with its hive */
        if(i==0) return -EINVAL;   /* the machine root is always staged */
        b->shadow.roots[i]=NULL;
    }
    if(live_users && !b->shadow.roots[1]) {
        if(sizeof(struct wr_key)+strlen(live_users->name)+1>3u*W32R_TEXT-b->allocated) return -E2BIG;
        users=calloc(1,sizeof(*users));if(!users) return -ENOMEM;
        users->name=strdup(live_users->name);if(!users->name) { free(users);return -ENOMEM; }
        users->hive=live_users->hive;b->allocated+=sizeof(*users)+strlen(users->name)+1;
        users->next=b->shadow.keys;b->shadow.keys=users;b->shadow.roots[1]=users;
    }
    /* Every parent is now the batch's own key or NULL; anything else would
     * be a live pointer the profile maintenance may free. */
    for(struct wr_key *k=b->shadow.keys;k;k=k->next) {
        if(k==users || !k->parent) continue;
        if(users && k->parent==live_users) { k->parent=users;continue; }
        if(driver_live_of(b,k->parent)==k->parent) return -EINVAL;
    }
    free(b->map);b->map=NULL;b->count=0;
    memset(&b->original,0,sizeof(b->original));b->published=1;
    return 0;
}
uint32_t wr_ndp_batch_dispatch(struct wr_ndp_batch *b,uint32_t pid,const void *in,size_t n,void *out,size_t cap,size_t *used)
{
    struct w32r_reply r={.version=W32R_VERSION,.error=87};struct w32r_request q;
    if(!b || !out || !used || cap<sizeof(r)) return 87;
    *used=sizeof(r);
    if(n>=sizeof(q)) {
        memcpy(&q,in,sizeof(q));
        /* The helper's own keys: HKLM, HKCU (its user's branch), HKCR and
         * its handles. HKU, HKCC and HKDD would reach keys the batch shares
         * with the live registry; loaded hives and compatibility records
         * are not part of a device installation. RegFlushKey succeeds: the
         * transaction persists what the capture records. */
        if(q.op<W32R_OPEN || q.op>W32R_FLUSH || q.key==W32R_HKU || q.key==W32R_HKCC || q.key==W32R_HKDD) r.error=5;
        else if(q.op==W32R_FLUSH) r.error=0;
        else return wr_dispatch(&b->shadow,pid,in,n,out,cap,used);
    }
    memcpy(out,&r,sizeof(r));return 0;
}
struct delta_index { struct wr_key **keys; size_t count; };
static int delta_order(const void *a,const void *b)
{
    uintptr_t x=(uintptr_t)(*(struct wr_key *const *)a)->parent,y=(uintptr_t)(*(struct wr_key *const *)b)->parent;
    return x<y?-1:x>y;
}
static int delta_index_build(struct wr_server *s,struct delta_index *x)
{
    size_t n=0;for(struct wr_key *k=s->keys;k;k=k->next) if(!k->deleted) n++;
    x->keys=malloc((n?n:1)*sizeof(*x->keys));x->count=0;if(!x->keys) return -ENOMEM;
    for(struct wr_key *k=s->keys;k;k=k->next) if(!k->deleted) x->keys[x->count++]=k;
    qsort(x->keys,x->count,sizeof(*x->keys),delta_order);return 0;
}
static size_t delta_children(const struct delta_index *x,const struct wr_key *parent,struct wr_key ***first)
{
    size_t lo=0,hi=x->count;
    while(lo<hi) { size_t mid=(lo+hi)/2;if((uintptr_t)x->keys[mid]->parent<(uintptr_t)parent) lo=mid+1;else hi=mid; }
    size_t end=lo;while(end<x->count && x->keys[end]->parent==parent) end++;
    *first=x->keys+lo;return end-lo;
}
struct delta_walk {
    struct delta_index view,ref;
    const struct wr_key *view_root,*ref_root;
    unsigned hive;
    uint32_t root,uid;
    struct wr_ndp_delta d;
    uint8_t *data;   /* NDP_VALUE_MAX: d.data of a SET */
    int (*emit)(void *,const struct wr_ndp_delta *);
    void *ctx;
};
/* The ANSI path of k below its hive's root, built only for a change: the
 * live registry may hold names the system code page cannot represent, and
 * only a key the co-installer changed must be representable. */
static int delta_path(const struct wr_key *k,const struct wr_key *root,char out[128])
{
    const struct wr_key *chain[64];unsigned n=0;
    for(;k && k!=root;k=k->parent) { if(n==64) return -E2BIG;chain[n++]=k; }
    if(k!=root) return -EINVAL;
    size_t at=0;out[0]=0;
    while(n--) {
        char ansi[512];if(!ciuki_reg_name_convert(chain[n]->name,1,ansi,sizeof(ansi))) return -EILSEQ;
        size_t len=strlen(ansi);if(at+(at?1:0)+len>=128) return -E2BIG;
        if(at) out[at++]='\\';
        memcpy(out+at,ansi,len+1);at+=len;
    }
    return 0;
}
static void delta_reset(struct delta_walk *w,uint32_t op)
{ memset(&w->d,0,sizeof(w->d));w->d.root=w->root;w->d.uid=w->uid;w->d.op=op; }
static int delta_value(struct delta_walk *w,const struct wr_key *k,const struct wr_key *root,const struct wr_value *v,uint32_t op)
{
    struct wr_ndp_delta *d=&w->d;delta_reset(w,op);
    int e=delta_path(k,root,d->key);if(e) return e;
    if(!ciuki_reg_name_convert(v->name,1,d->name,sizeof(d->name)) || !ciuki_reg_ansi_name(d->name,sizeof(d->name))) return -EILSEQ;
    if(op==NDC_SET) {
        d->type=v->type;
        if(v->type==NDP_STRING || v->type==NDP_EXPAND_STRING || v->type==NDP_MULTI_STRING) {
            if(v->bytes<2 || v->bytes%2 || v->data[v->bytes-1] || v->data[v->bytes-2]) return -EILSEQ;
            size_t produced,required;
            enum ciuki_ansi_result r=ciuki_ansi_from_utf16(ciuki_system_ansi_page(),v->data,v->bytes/2,w->data,NDP_VALUE_MAX,&produced,&required);
            if(r!=CIUKI_ANSI_OK) return r==CIUKI_ANSI_SHORT?-E2BIG:-EILSEQ;
            d->bytes=(uint32_t)produced;
        } else {
            if(v->bytes>NDP_VALUE_MAX) return -E2BIG;
            d->bytes=v->bytes;if(v->bytes) memcpy(w->data,v->data,v->bytes);
        }
        d->data=w->data;
    }
    return w->emit(w->ctx,d);
}
static int delta_key(struct delta_walk *w,const struct wr_key *k,const struct wr_key *root,uint32_t op)
{
    delta_reset(w,op);int e=delta_path(k,root,w->d.key);
    return e?e:w->emit(w->ctx,&w->d);
}
static int delta_same(const struct wr_value *a,const struct wr_value *b)
{ return a->type==b->type && a->bytes==b->bytes && (!a->bytes || !memcmp(a->data,b->data,a->bytes)); }
static int delta_child(struct delta_walk *w,const struct wr_key *k)
{ return k->hive==w->hive && !wr_reserved_key(k); }
/* v: a view key; r: the reference key of the same path, or NULL. */
static int delta_recurse(struct delta_walk *w,struct wr_key *v,struct wr_key *r,unsigned depth)
{
    if(depth>64) return -E2BIG;
    int e=0;
    if(!r && v!=w->view_root) { e=delta_key(w,v,w->view_root,NDC_KEY);if(e) return e; }
    for(struct wr_value *x=v->values;x;x=x->next) {
        struct wr_value *y=r?value(r,x->name):NULL;
        if(!y || !delta_same(x,y)) { e=delta_value(w,v,w->view_root,x,NDC_SET);if(e) return e; }
    }
    for(struct wr_value *y=r?r->values:NULL;y;y=y->next)
        if(!value(v,y->name)) { e=delta_value(w,v,w->view_root,y,NDC_DELETE);if(e) return e; }
    struct wr_key **vc=NULL,**rc=NULL;
    size_t vn=delta_children(&w->view,v,&vc),rn=r?delta_children(&w->ref,r,&rc):0;
    for(size_t i=0;i<vn;i++) if(delta_child(w,vc[i])) {
        struct wr_key *match=NULL;
        for(size_t j=0;j<rn && !match;j++) if(delta_child(w,rc[j]) && wr_equal(vc[i]->name,rc[j]->name)) match=rc[j];
        e=delta_recurse(w,vc[i],match,depth+1);if(e) return e;
    }
    for(size_t j=0;j<rn;j++) if(delta_child(w,rc[j])) {
        int found=0;
        for(size_t i=0;i<vn && !found;i++) if(delta_child(w,vc[i]) && wr_equal(vc[i]->name,rc[j]->name)) found=1;
        if(!found) { e=delta_key(w,rc[j],w->ref_root,NDC_TREE);if(e) return e; }
    }
    return 0;
}
int wr_ndp_batch_diff(struct wr_ndp_batch *view,struct wr_ndp_batch *reference,
                      int (*emit)(void *,const struct wr_ndp_delta *),void *ctx)
{
    if(!view || !reference || !emit || view->view.count!=reference->view.count) return -EINVAL;
    struct delta_walk *w=calloc(1,sizeof(*w));if(!w) return -ENOMEM;
    w->data=malloc(NDP_VALUE_MAX);if(!w->data) { free(w);return -ENOMEM; }
    w->emit=emit;w->ctx=ctx;
    int e=delta_index_build(&view->shadow,&w->view);
    if(!e) e=delta_index_build(&reference->shadow,&w->ref);
    for(unsigned i=0;!e && i<view->view.count;i++) {
        const struct wr_ndp_root *a=&view->view.roots[i],*b=&reference->view.roots[i];
        if(a->root!=b->root || a->uid!=b->uid || a->key->hive!=b->key->hive) { e=-EINVAL;break; }
        w->hive=a->key->hive;w->root=a->root;w->uid=a->uid;w->view_root=a->key;w->ref_root=b->key;
        e=delta_recurse(w,a->key,b->key,0);
    }
    free(w->view.keys);free(w->ref.keys);free(w->data);free(w);return e;
}
