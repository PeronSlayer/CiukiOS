/* Volatile physical tree index. One FAT enumeration per opened directory;
 * AVL lookup/successor by actual LFN and a second index by actual SFN.
 * All nodes live until the reservation ends, including removed names, so a
 * continuation can ask for the successor of a name that no longer exists.
 * The durable relocation log, not this cache, is recovery authority.
 * SPDX-License-Identifier: GPL-2.0-only */
struct index_node;
struct index_key {
    struct index_key *left,*right;
    struct index_node *node;
    const char *name;
    unsigned height;
};
struct index_node {
    struct index_node *allocated;
    struct index_key long_key,short_key,*names,*aliases;
    uint32_t first;
    bool dir,loaded,live;
    char alias[40],name[];
};
struct tree_index {
    struct index_node *allocated,*root;
    unsigned entries,scans,lookups,bytes;
};
static unsigned index_height(struct index_key *k) { return k ? k->height : 0; }
static void index_height_set(struct index_key *k)
{ unsigned a=index_height(k->left),b=index_height(k->right); k->height=1+(a>b?a:b); }
static struct index_key *index_rotate(struct index_key *k,bool left)
{
    struct index_key *r=left?k->right:k->left;
    if(left) { k->right=r->left; r->left=k; } else { k->left=r->right; r->right=k; }
    index_height_set(k); index_height_set(r); return r;
}
static struct index_key *index_insert(struct index_key *root,struct index_key *key)
{
    if(!root) { key->height=1; return key; }
    int n=compare(key->name,root->name);
    if(!n) { root->node=key->node; return root; }
    if(n<0) root->left=index_insert(root->left,key); else root->right=index_insert(root->right,key);
    index_height_set(root);
    if(index_height(root->left)>index_height(root->right)+1) {
        if(compare(key->name,root->left->name)>0) root->left=index_rotate(root->left,true);
        return index_rotate(root,false);
    }
    if(index_height(root->right)>index_height(root->left)+1) {
        if(compare(key->name,root->right->name)<0) root->right=index_rotate(root->right,false);
        return index_rotate(root,true);
    }
    return root;
}
static struct index_node *index_find(struct index_key *key,const char *name)
{
    while(key) { int n=compare(name,key->name); if(!n) return key->node->live?key->node:NULL; key=n<0?key->left:key->right; }
    return NULL;
}
static struct index_key *index_after(struct index_key *key,const char *after)
{
    struct index_key *best=NULL;
    while(key) {
        if(!after || compare(key->name,after)>0) { best=key; key=key->left; } else key=key->right;
    }
    return best;
}
static struct index_node *index_add(struct tree_index *i,struct index_node *parent,const struct fat_entry *entry)
{
    size_t n=strlen(entry->name);
    struct index_node *v=fs_alloc(sizeof(*v)+n+1); if(!v) return NULL;
    memset(v,0,sizeof(*v)); memcpy(v->name,entry->name,n+1); memcpy(v->alias,entry->alias,sizeof(v->alias));
    v->alias[sizeof(v->alias)-1]=0; v->first=entry->first; v->dir=(entry->attr&FAT_ATTR_DIR)!=0; v->live=true;
    v->allocated=i->allocated; i->allocated=v; i->entries++; i->bytes+=(unsigned)(sizeof(*v)+n+1);
    v->long_key.node=v; v->long_key.name=v->name; v->short_key.node=v; v->short_key.name=v->alias;
    if(parent) {
        parent->names=index_insert(parent->names,&v->long_key);
        if(v->alias[0]) parent->aliases=index_insert(parent->aliases,&v->short_key);
    }
    return v;
}
static int index_load(struct exec *x,struct index_node *d)
{
    if(!d->dir) return -FS_ENOTDIR;
    if(d->loaded) return 0;
    struct fat_entry *entry=fs_alloc(sizeof(*entry)); if(!entry) return -FS_ENOMEM;
    uint32_t cursor=0; int e=0; x->index->scans++;
    while(!(e=fat_next(x->v,d->first,&cursor,entry))) {
        if((entry->attr&FAT_ATTR_VOLUME) || !compare(entry->name,".") || !compare(entry->name,"..")) continue;
        if(!index_add(x->index,d,entry)) { e=-FS_ENOMEM; break; }
        if(!(x->index->entries&255)) fs_service();
    }
    fs_free(entry);
    if(e==-FS_ENOENT) { d->loaded=true; e=0; }
    return e;
}
static int index_open(struct exec *x)
{
    if(x->index) return 0;
    struct tree_index *i=fs_alloc(sizeof(*i)); if(!i) return -FS_ENOMEM;
    memset(i,0,sizeof(*i)); x->index=i;
    struct fat_entry *e=fs_alloc(sizeof(*e)); if(!e) return -FS_ENOMEM;
    memset(e,0,sizeof(*e)); e->first=x->v->root; e->attr=FAT_ATTR_DIR;
    i->root=index_add(i,NULL,e); fs_free(e); return i->root ? 0 : -FS_ENOMEM;
}
static void index_close(struct exec *x)
{
    if(!x->index) return;
    exec_log("[layout] planner index: entries=%u scans=%u lookups=%u bytes=%u",x->index->entries,x->index->scans,x->index->lookups,x->index->bytes);
    struct index_node *v=x->index->allocated;
    while(v) { struct index_node *next=v->allocated; fs_free(v); v=next; }
    fs_free(x->index); x->index=NULL;
}
static int index_path(struct exec *x,const char *path,struct index_node **out)
{
    struct index_node *d=x->index->root; x->index->lookups++;
    if(!path || path[0]!='/') return -FS_EINVAL;
    for(const char *p=path+1;*p;) {
        const char *end=p; while(*end && *end!='/') end++;
        size_t n=(size_t)(end-p); if(!n || n>=FS_NAME_BYTES) return -FS_EINVAL;
        int e=index_load(x,d); if(e) return e;
        char name[FS_NAME_BYTES]; memcpy(name,p,n); name[n]=0;
        struct index_node *v=index_find(d->names,name); if(!v) v=index_find(d->aliases,name);
        if(!v) return -FS_ENOENT;
        d=v; p=*end?end+1:end;
    }
    *out=d; return 0;
}
static int index_kind(void *ctx,const char *path)
{
    struct exec *x=ctx; struct index_node *v=NULL; int e=index_path(x,path,&v);
    return !e ? (v->dir?2:1) : e==-FS_ENOENT || e==-FS_ENOTDIR ? 0 : e;
}
static int index_next(void *ctx,const char *path,const char *after,char name[FS_NAME_BYTES],bool *dir)
{
    struct exec *x=ctx; struct index_node *v=NULL; int e=index_path(x,path,&v);
    if(!e) e=index_load(x,v);
    if(e) return e;
    struct index_key *key=index_after(v->names,after);
    while(key && !key->node->live) key=index_after(v->names,key->name);
    if(!key) return 0;
    memcpy(name,key->name,strlen(key->name)+1); *dir=key->node->dir; return 1;
}
/* Called only after a complete, durable operation. Keep a moved directory's
 * cached children and first cluster; refresh the destination's real alias. */
static int index_changed(struct exec *x,const char *from,const char *to)
{
    struct index_node *source=NULL,*parent=NULL;
    int e=from?index_path(x,from,&source):0;
    if(e) return e;
    char directory[NL_PLAN_PATH]; split(to,directory);
    e=index_path(x,directory,&parent);
    if(!e) e=index_load(x,parent);
    if(!e) e=walk(x->v,to,&x->c);
    if(e) return e;
    struct index_node *v=index_add(x->index,parent,&x->c); if(!v) return -FS_ENOMEM;
    if(source) {
        v->names=source->names; v->aliases=source->aliases; v->loaded=source->loaded;
        source->names=source->aliases=NULL; source->live=false;
    }
    return 0;
}
