/* SPDX-License-Identifier: MIT -- native Send To providers, included by operations.inc.
 * Briefcase tracks contents, not FAT timestamps. A changed pair is never merged
 * by guessing: the user chooses a direction or splits the relationship. */
#define BC_FILE ".ciuki-briefcase"
#define BC_LOCK ".ciuki-briefcase.lock"
#define BC_RECORD (2u*FM_PATH+16u)
static int bc_cancel(const struct fm_send_callbacks *c)
{ return c && c->cancelled && c->cancelled(c->ctx) ? -ECANCELED : 0; }
static int bc_write(const struct fm_vfs *fs,int fd,const void *p,unsigned n)
{
    const uint8_t *b=p;
    while(n) { int r=fs->write(fs->ctx,fd,b,n); if(r==-EINTR)continue; if(r<=0)return r?r:-EIO; b+=r;n-=(unsigned)r; }
    return 0;
}
static void bc_put64(uint8_t *p,uint64_t n)
{ for(unsigned i=0;i<8;i++)p[i]=(uint8_t)(n>>(8*i)); }
static uint64_t bc_get64(const uint8_t *p)
{ uint64_t n=0;for(unsigned i=0;i<8;i++)n|=(uint64_t)p[i]<<(8*i);return n; }
static int bc_relative(const char *p)
{
    if(!p[0] || p[0]=='/' || strlen(p)>=FM_PATH || strchr(p,'\\'))return 0;
    for(const char *q=p;*q;) { const char *e=strchr(q,'/');size_t n=e?(size_t)(e-q):strlen(q);
        if(!n || (n==1 && q[0]=='.') || (n==2 && q[0]=='.' && q[1]=='.'))return 0;
        q=e?e+1:q+n;if(e && !*q)return 0;
    }
    return 1;
}
static int bc_absolute(const char *p)
{ return p && p[0]=='/' && (!p[1] || bc_relative(p+1)); }
static int bc_ancestor(const struct fm_vfs *fs,const char *path)
{
    char *parent=malloc(FM_PATH),*marker=malloc(FM_PATH);if(!parent || !marker) { free(parent);free(marker);return -ENOMEM; }
    int e=fm_parent(parent,path);
    while(!e && parent[0]) {
        e=fm_join(marker,parent,BC_FILE);if(e)break;struct fm_meta m;int n=fs->stat_path(fs->ctx,marker,&m);
        if(!n) { e=-EINVAL;break; }if(n!=-ENOENT) { e=n;break; }
        if(!strcmp(parent,"/"))break;
        char *next=strdup(parent);if(!next) { e=-ENOMEM;break; }e=fm_parent(parent,next);free(next);
    }
    free(parent);free(marker);return e;
}
static int bc_path(char *out,const char *root,const char *relative)
{
    if(!bc_relative(relative))return -EINVAL;
    int n=snprintf(out,FM_PATH,"%s%s%s",root,!strcmp(root,"/")?"":"/",relative);
    return n<0 || n>=FM_PATH?-ENAMETOOLONG:0;
}
static int bc_fingerprint(const struct fm_vfs *fs,const char *path,uint64_t *hash,const struct fm_send_callbacks *cb)
{
    struct fm_meta before,after;int e=fs->stat_path(fs->ctx,path,&before);if(e)return e;
    if(before.type==FM_DIR) { *hash=0;return 0; }
    if(before.type!=FM_FILE)return -ENOTSUP;
    uint8_t *buffer=malloc(FM_CHUNK);if(!buffer)return -ENOMEM;
    int fd=fs->open(fs->ctx,path,0);if(fd<0) { free(buffer);return fd; }
    uint64_t total=0,h=UINT64_C(1469598103934665603);
    while(!e) {
        e=bc_cancel(cb);if(e)break;
        int n=fs->read(fs->ctx,fd,buffer,FM_CHUNK);if(n==-EINTR)continue;
        if(n<0) { e=n;break; } if(!n)break;
        h=op_hash(h,buffer,(unsigned)n);total+=(unsigned)n;
    }
    int close_error=fs->close(fs->ctx,fd);if(!e)e=close_error;free(buffer);
    if(!e)e=fs->stat_path(fs->ctx,path,&after);
    if(!e && (before.type!=after.type || before.dev!=after.dev || before.ino!=after.ino || before.modified!=after.modified || before.size!=after.size || total!=before.size))e=-EBUSY;
    if(!e)*hash=op_hash(h,&total,sizeof(total));
    return e;
}

/* fx-bc-ax8: one Briefcase. A folder created by the Briefcase window carries
 * that model's catalogue (CIUKIBC1); Send To, Update Status, Update and Split
 * then use the same model, so the window sees Explorer's Adds (it reloads a
 * changed catalogue) and both share baselines, reconcilers and replica
 * notifications. Builds without the model keep refusing such a folder. */
#include "../accessories/briefcase.h"
extern __typeof__(bc_open) bc_open __attribute__((weak));
extern __typeof__(bc_close) bc_close __attribute__((weak));
extern __typeof__(bc_add) bc_add __attribute__((weak));
extern __typeof__(bc_refresh) bc_refresh __attribute__((weak));
extern __typeof__(bc_update) bc_update __attribute__((weak));
extern __typeof__(bc_split) bc_split __attribute__((weak));
extern __typeof__(bc_member_states) bc_member_states __attribute__((weak));
static int bc_shared(const struct fm_vfs *fs,const char *root)
{
    char *path=malloc(FM_PATH);if(!path)return -ENOMEM;
    int e=fm_join(path,root,BC_FILE),fd=e?e:fs->open(fs->ctx,path,0);free(path);
    if(fd<0)return fd==-ENOENT?0:fd;
    char magic[8];unsigned got=0;
    while(got<sizeof(magic)) { int n=fs->read(fs->ctx,fd,magic+got,(unsigned)sizeof(magic)-got);if(n==-EINTR)continue;if(n<=0)break;got+=(unsigned)n; }
    fs->close(fs->ctx,fd);
    return got==sizeof(magic) && !memcmp(magic,"CIUKIBC1",8);
}
static int bc_shared_checkpoint(void *ctx) { return bc_cancel(ctx); }
/* The registered reconcilers and replica notifications through the same COM
 * worker as the Briefcase window (apps/accessories/briefcase_main.c). */
#include "../accessories/com_bridge.h"
extern __typeof__(acc_com_run) acc_com_run __attribute__((weak));
#define BC_WORKER "/System/Win32/reconcile.exe"
static int bc_shared_reconcile(void *ctx,const char *document,const char *a,const char *b,const char *output)
{ const char *args[]={document,a,b,output};return acc_com_run(BC_WORKER,args,4,255u,bc_shared_checkpoint,ctx); }
static int bc_shared_notify(void *ctx,const char *document,const char *replica,const char *other,const char *output)
{ const char *args[]={"/notify",document,replica,other,output?output:"-"};return acc_com_run(BC_WORKER,args,5,output?0x1eu:0x0eu,bc_shared_checkpoint,ctx); }
static int bc_shared_propagate(void *ctx,const char *document,const char *changed,const char *unchanged)
{ const char *args[]={"/propagate",document,changed,unchanged};return acc_com_run(BC_WORKER,args,4,0x0eu,bc_shared_checkpoint,ctx); }
static int bc_shared_open(const struct fm_vfs *fs,const char *root,const struct fm_send_callbacks *cb,struct briefcase **out)
{
    *out=NULL;if(!bc_open)return -ENOTSUP;
    struct briefcase *b=calloc(1,sizeof(*b));if(!b)return -ENOMEM;
    int e=bc_open(b,fs,root,0);
    if(e){free(b);return e;}
    b->checkpoint=bc_shared_checkpoint;b->checkpoint_ctx=(void *)cb;
    if(acc_com_run) { b->reconcile=bc_shared_reconcile;b->notify=bc_shared_notify;b->propagate=bc_shared_propagate;b->reconcile_ctx=(void *)cb; }
    *out=b;return 0;
}
static void bc_shared_close(struct briefcase *b) { if(b){bc_close(b);free(b);} }
/* A new Briefcase is the shared model's when this build links it. */
static int bc_shared_create(const struct fm_vfs *fs,const char *root)
{
    if(!bc_open)return 0;
    char *path=malloc(FM_PATH);if(!path)return -ENOMEM;
    struct fm_meta m;int e=fm_join(path,root,BC_FILE);
    int r=e?e:fs->stat_path(fs->ctx,path,&m);free(path);
    if(r!=-ENOENT)return r?r:0;
    e=fs->stat_path(fs->ctx,root,&m);
    if(e==-ENOENT)e=fs->mkdir(fs->ctx,root);
    else if(!e && m.type!=FM_DIR)e=-ENOTDIR;
    if(e)return e;
    struct briefcase *b=calloc(1,sizeof(*b));if(!b)return -ENOMEM;
    e=bc_open(b,fs,root,1);if(!e)bc_close(b);free(b);
    return e?e:1;
}
static int bc_shared_add(const struct fm_vfs *fs,const char *root,char *const *paths,unsigned count,const struct fm_send_callbacks *cb)
{
    struct briefcase *b;int e=bc_shared_open(fs,root,cb,&b);
    for(unsigned i=0;!e && i<count;i++)e=bc_add(b,paths[i]);
    bc_shared_close(b);return e;
}
static enum fm_briefcase_state bc_shared_state(enum bc_status s)
{
    return s==BC_CURRENT?FM_BC_CURRENT:s==BC_FROM_ORIGINAL?FM_BC_UPDATE_COPY:s==BC_TO_ORIGINAL?FM_BC_UPDATE_ORIGINAL:
           s==BC_CONFLICT?FM_BC_CONFLICT:s==BC_ORIGINAL_MISSING?FM_BC_ORPHAN:s==BC_COPY_MISSING?FM_BC_COPY_MISSING:FM_BC_UNAVAILABLE;
}
/* Rows: each relationship, then each file of a folder relationship with its
 * own state (catalogue v3), as the Windows 98 Update dialog lists files. */
static int bc_shared_records(const struct fm_vfs *fs,const char *root,struct fm_briefcase *out)
{
    struct briefcase *b;int e=bc_shared_open(fs,root,NULL,&b);if(e)return e;
    unsigned rows=b->count;
    for(unsigned i=0;i<b->count;i++)rows+=b->entries[i].member_count;
    if(rows>FM_BRIEFCASE_FILES)rows=FM_BRIEFCASE_FILES;
    if(rows) { out->records=calloc(rows,sizeof(*out->records));if(!out->records)e=-ENOMEM; }
    unsigned n=0;
    for(unsigned i=0;!e && i<b->count && n<rows;i++) {
        const struct bc_entry *v=&b->entries[i];struct fm_briefcase_record *r=&out->records[n++];
        snprintf(r->source,sizeof(r->source),"%s",v->original);snprintf(r->member,sizeof(r->member),"%s",v->name);
        r->directory=(unsigned)v->tree;
        for(unsigned k=0;!e && k<v->member_count && n<rows;k++) {
            r=&out->records[n++];
            if(fm_join(r->source,v->original,v->members[k].path) || fm_join(r->member,v->name,v->members[k].path))e=-ENAMETOOLONG;
            r->directory=v->members[k].type==FM_DIR;
        }
    }
    if(!e){out->count=n;out->shared=1;}
    bc_shared_close(b);return e;
}
/* The relationship of a row; *member receives a folder file's relative path. */
static int bc_shared_index(const struct briefcase *b,const struct fm_briefcase_record *r,const char **member)
{
    const char *slash=strchr(r->member,'/');size_t n=slash?(size_t)(slash-r->member):strlen(r->member);
    if(member)*member=slash?slash+1:NULL;
    for(unsigned i=0;i<b->count;i++) {
        const struct bc_entry *v=&b->entries[i];
        if(strlen(v->name)!=n || strncmp(v->name,r->member,n))continue;
        if(!slash)return fm_same_path(v->original,r->source)?(int)i:-EBUSY;
        char *source=malloc(FM_PATH);if(!source)return -ENOMEM;
        int match=v->tree && !fm_join(source,v->original,slash+1) && fm_same_path(source,r->source);
        free(source);return match?(int)i:-EBUSY;
    }
    return -EBUSY;   /* rebound or removed by another window */
}
static int bc_shared_update(const struct fm_vfs *fs,const char *root,const struct fm_briefcase_record *expected,enum fm_briefcase_action action,const struct fm_send_callbacks *cb)
{
    struct briefcase *b;int e=bc_shared_open(fs,root,cb,&b);if(e)return e;
    const char *member=NULL;
    int index=expected?bc_shared_index(b,expected,&member):-1;
    if(index<-1)e=index;
    else if(action==FM_BC_SPLIT && member)e=-EINVAL;   /* a folder is split as a whole */
    else if(action==FM_BC_SPLIT) {
        if(expected)e=bc_split(b,(unsigned)index);
        else while(!e && b->count)e=bc_split(b,b->count-1);
    } else if(expected) e=bc_update(b,(unsigned)index,action==FM_BC_KEEP_ORIGINAL?BC_USE_ORIGINAL:action==FM_BC_KEEP_COPY?BC_USE_COPY:BC_AUTOMATIC);
    else if(action!=FM_BC_UPDATE) e=-EINVAL;
    else {
        /* Update All never advances a conflict or an unavailable pair. */
        e=bc_refresh(b);
        for(unsigned i=0;!e && i<b->count;i++) {
            enum bc_status s=b->entries[i].status;
            if(s==BC_CONFLICT || s==BC_ORIGINAL_MISSING || s==BC_UNAVAILABLE)continue;
            e=bc_update(b,i,BC_AUTOMATIC);
            if(e==-EEXIST)e=0;
        }
    }
    bc_shared_close(b);return e;
}
static int bc_shared_status(const struct fm_vfs *fs,const struct fm_briefcase *fb,unsigned index,enum fm_briefcase_state *state,const struct fm_send_callbacks *cb)
{
    if(index>=fb->count)return -EINVAL;
    struct briefcase *b;int e=bc_shared_open(fs,fb->root,cb,&b);if(e)return e;
    const char *member=NULL;
    int i=bc_shared_index(b,&fb->records[index],&member);
    if(i<0)e=i;else e=bc_refresh(b);
    if(!e)*state=bc_shared_state(b->entries[i].status);
    if(!e && member) {
        struct bc_member_state *states=NULL;unsigned count=0;
        e=bc_member_states?bc_member_states(b,(unsigned)i,&states,&count):-ENOTSUP;
        unsigned k=0;while(!e && k<count && strcmp(states[k].path,member))k++;
        if(!e)*state=k<count?bc_shared_state(states[k].status):FM_BC_BOTH_MISSING;
        free(states);
    }
    bc_shared_close(b);return e;
}
void fm_briefcase_free(struct fm_briefcase *b)
{ if(b) { free(b->records);memset(b,0,sizeof(*b)); } }
static int bc_save(const struct fm_vfs *fs,const struct fm_briefcase *b)
{
    unsigned bytes=12+b->count*BC_RECORD;uint8_t *data=calloc(1,bytes);char *path=malloc(FM_PATH);
    if(!data || !path) { free(data);free(path);return -ENOMEM; }
    memcpy(data,"CIUKBC01",8);desk_link_put32(data+8,b->count);
    for(unsigned i=0;i<b->count;i++) {
        const struct fm_briefcase_record *r=&b->records[i];uint8_t *p=data+12+i*BC_RECORD;
        memcpy(p,r->source,strlen(r->source)+1);memcpy(p+FM_PATH,r->member,strlen(r->member)+1);
        bc_put64(p+2*FM_PATH,r->baseline);desk_link_put32(p+2*FM_PATH+8,r->directory);
    }
    int e=fm_join(path,b->root,BC_FILE);if(!e)e=op_publish(fs,path,data,bytes);
    free(path);free(data);return e;
}
int fm_briefcase_open(const struct fm_vfs *fs,const char *root,int create,struct fm_briefcase *b)
{
    if(!bc_absolute(root) || strlen(root)>=FM_PATH)return -EINVAL;
    memset(b,0,sizeof(*b));strcpy(b->root,root);
    int shared=bc_shared(fs,root);if(shared<0)return shared;
    if(!shared && create && bc_absolute(root)) { shared=bc_shared_create(fs,root);if(shared<0)return shared; }
    if(shared)return bc_shared_records(fs,root,b);
    int e=bc_ancestor(fs,root);if(e)return e;
    if(create) {
        struct fm_meta directory;e=fs->stat_path(fs->ctx,root,&directory);
        if(e==-ENOENT)e=fs->mkdir(fs->ctx,root);
        else if(!e && directory.type!=FM_DIR)e=-ENOTDIR;
    }
    char *path=malloc(FM_PATH);if(!path)return -ENOMEM;
    if(!e)e=fm_join(path,root,BC_FILE);
    uint8_t *data=NULL;unsigned bytes=0;if(!e)e=op_read(fs,path,&data,12+FM_BRIEFCASE_FILES*BC_RECORD,&bytes);
    free(path);
    if(e==-ENOENT && create) {
        uint8_t empty[12]={0};memcpy(empty,"CIUKBC01",8);
        char *manifest=malloc(FM_PATH);if(!manifest)return -ENOMEM;
        e=fm_join(manifest,root,BC_FILE);if(!e)e=fm_write_new(fs,manifest,empty,sizeof(empty));free(manifest);
        if(e==-EEXIST)return fm_briefcase_open(fs,root,0,b);
        return e;
    }
    if(e)return e;
    unsigned count=bytes>=12?desk_link_get32(data+8):0;
    if(bytes<12 || memcmp(data,"CIUKBC01",8) || count>FM_BRIEFCASE_FILES || bytes!=12+count*BC_RECORD)e=-EINVAL;
    if(!e && count) { b->records=calloc(count,sizeof(*b->records));if(!b->records)e=-ENOMEM; }
    for(unsigned i=0;i<count && !e;i++) {
        const uint8_t *p=data+12+i*BC_RECORD;struct fm_briefcase_record *r=&b->records[i];
        if(!memchr(p,0,FM_PATH) || !memchr(p+FM_PATH,0,FM_PATH) || p[0]!='/') { e=-EINVAL;break; }
        strcpy(r->source,(const char *)p);strcpy(r->member,(const char *)p+FM_PATH);
        r->baseline=bc_get64(p+2*FM_PATH);r->directory=desk_link_get32(p+2*FM_PATH+8);
        if(!bc_absolute(r->source) || !bc_relative(r->member) || r->directory>1 || fm_beneath(r->source,root))e=-EINVAL;
        for(unsigned j=0;j<i && !e;j++)if(fm_same_path(r->member,b->records[j].member))e=-EINVAL;
    }
    free(data);if(e)fm_briefcase_free(b);else b->count=count;return e;
}
static int bc_lock_inner(const struct fm_vfs *fs,const char *root,char *path)
{
    int e=fm_join(path,root,BC_LOCK);if(e)return e;
    uint32_t pid=0;uint64_t start=0;e=undo_owner(0,&pid,&start);if(e)return e;
    uint8_t data[20]={0};memcpy(data,"BCLK",4);desk_link_put32(data+4,pid);bc_put64(data+8,start);
    for(unsigned retry=0;retry<2;retry++) {
        e=fm_write_new(fs,path,data,sizeof(data));if(e!=-EEXIST)return e;
        uint8_t *old=NULL;unsigned n=0;e=op_read(fs,path,&old,sizeof(data),&n);
        if(e || n!=sizeof(data) || memcmp(old,"BCLK",4)) { free(old);return -EBUSY; }
        uint32_t actual=0;uint64_t identity=0;e=undo_owner(desk_link_get32(old+4),&actual,&identity);
        int stale=e==-ESRCH || (!e && identity!=bc_get64(old+8));free(old);
        if(!stale)return -EBUSY;
        e=fs->unlink(fs->ctx,path);if(e)return e;
    }
    return -EBUSY;
}
/* Serialize inspect/recover/exclusive-create, not the transfer itself. Two
 * recoverers must never unlink the live lock just created by the other. */
static int bc_lock(const struct fm_vfs *fs,const char *root,char *path)
{
    int e=undo_guard(1);if(e)return e==-EEXIST?-EBUSY:e;
    e=bc_lock_inner(fs,root,path);
    int released=undo_guard(0);return e?e:released;
}
/* Compare against the observation which selected the update direction. Never
 * accept a later read as a replacement for that observation. ENOENT is part of
 * the snapshot too, including during import and descendant discovery. */
static int bc_matches(const struct fm_vfs *fs,const char *path,int state,uint64_t hash,const struct fm_send_callbacks *cb)
{
    if(state && state!=-ENOENT)return state;
    uint64_t observed=0;int e=bc_fingerprint(fs,path,&observed,cb);
    if(e && e!=-ENOENT)return e;
    return e!=state || (!e && observed!=hash)?-EBUSY:0;
}
static int bc_copy(const struct fm_vfs *fs,const char *from,const char *to,uint64_t expected,int target_state,uint64_t target_hash,const struct fm_send_callbacks *cb)
{
    int e=bc_matches(fs,from,0,expected,cb);if(e)return e;
    e=bc_matches(fs,to,target_state,target_hash,cb);if(e)return e;
    struct fm_meta before; e=fs->stat_path(fs->ctx,from,&before);if(e)return e;
    char *temp=malloc(FM_PATH);uint8_t *buf=malloc(FM_CHUNK);if(!temp || !buf) { free(temp);free(buf);return -ENOMEM; }
    static unsigned serial;int output=-EEXIST;
    for(unsigned i=0;i<32 && output==-EEXIST;i++) {
        unsigned id=__atomic_add_fetch(&serial,1,__ATOMIC_RELAXED);int n=snprintf(temp,FM_PATH,"%s.bc-%u.tmp",to,id);
        if(n<0 || n>=FM_PATH) { output=-ENAMETOOLONG;break; }output=fs->open(fs->ctx,temp,1);
    }
    if(output<0) { free(temp);free(buf);return output; }
    int input=fs->open(fs->ctx,from,0);if(input<0)e=input;
    uint64_t h=UINT64_C(1469598103934665603),total=0;
    while(!e) {
        e=bc_cancel(cb);if(e)break;
        int n=fs->read(fs->ctx,input,buf,FM_CHUNK);if(n==-EINTR)continue;
        if(n<0) { e=n;break; }if(!n)break;
        h=op_hash(h,buf,(unsigned)n);total+=(unsigned)n;e=bc_write(fs,output,buf,(unsigned)n);
    }
    if(input>=0) { int c=fs->close(fs->ctx,input);if(!e)e=c; }
    if(!e && (op_hash(h,&total,sizeof(total))!=expected || total!=before.size))e=-EBUSY;
    if(!e)e=fs->sync(fs->ctx,output);
    int c=fs->close(fs->ctx,output);if(!e)e=c;
    if(!e && fs->metadata)e=fs->metadata(fs->ctx,temp,&before);
    if(!e)e=bc_cancel(cb);
    if(!e)e=bc_matches(fs,from,0,expected,cb);
    if(!e)e=bc_matches(fs,to,target_state,target_hash,cb);
    if(!e)e=fs->rename(fs->ctx,temp,to);
    if(e)fs->unlink(fs->ctx,temp);
    free(temp);free(buf);return e;
}
static int bc_add_record(const struct fm_vfs *fs,struct fm_briefcase *b,const char *source,const char *member,int directory,uint64_t baseline)
{
    if(b->count>=FM_BRIEFCASE_FILES)return -E2BIG;
    struct fm_briefcase_record *p=realloc(b->records,(b->count+1)*sizeof(*p));if(!p)return -ENOMEM;b->records=p;
    struct fm_briefcase_record *r=&p[b->count];memset(r,0,sizeof(*r));strcpy(r->source,source);strcpy(r->member,member);r->directory=directory;r->baseline=baseline;
    b->count++;int e=bc_save(fs,b);if(e)b->count--;return e;
}
static int bc_member_index(const struct fm_briefcase *b,const char *member)
{ for(unsigned i=0;i<b->count;i++)if(fm_same_path(b->records[i].member,member))return (int)i;return -1; }
/* A bounded explicit directory stack also rejects nested Briefcases. */
static int bc_import(const struct fm_vfs *fs,struct fm_briefcase *b,const char *source,const char *member,const struct fm_send_callbacks *cb)
{
    struct fm_frame *frames=calloc(FM_DEPTH,sizeof(*frames));if(!frames)return -ENOMEM;
    strcpy(frames[0].source,source);strcpy(frames[0].target,member);unsigned depth=1;int e=0;char *local=malloc(FM_PATH);
    if(!local) { free(frames);return -ENOMEM; }
    while(depth && !e) {
        struct fm_frame *f=&frames[depth-1];e=bc_cancel(cb);if(e)break;
        if(!f->phase) {
            if(fm_beneath(f->source,b->root) || fm_beneath(b->root,f->source)) { e=-EINVAL;break; }
            e=fs->stat_path(fs->ctx,f->source,&f->meta);if(e)break;
            e=bc_path(local,b->root,f->target);if(e)break;
            int index=bc_member_index(b,f->target);
            if(index>=0) {
                if(!fm_same_path(b->records[index].source,f->source)) { e=-EEXIST;break; }
            } else if(f->meta.type==FM_DIR) {
                char *nested=malloc(FM_PATH);struct fm_meta m;if(!nested) { e=-ENOMEM;break; }
                e=fm_join(nested,f->source,BC_FILE);if(!e) { int n=fs->stat_path(fs->ctx,nested,&m);if(!n)e=-EINVAL;else if(n!=-ENOENT)e=n; }free(nested);if(e)break;
                e=fs->mkdir(fs->ctx,local);if(e)break;
                e=bc_add_record(fs,b,f->source,f->target,1,0);if(e) { fs->rmdir(fs->ctx,local);break; }
            } else if(f->meta.type==FM_FILE) {
                struct fm_meta m;e=fs->stat_path(fs->ctx,local,&m);if(!e) { e=-EEXIST;break; }if(e!=-ENOENT)break;e=0;
                uint64_t hash;e=bc_fingerprint(fs,f->source,&hash,cb);
                if(!e)e=bc_copy(fs,f->source,local,hash,-ENOENT,0,cb);
                if(!e) { e=bc_add_record(fs,b,f->source,f->target,0,hash);
                    /* Roll back only the bytes we published. A metadata-save
                     * failure must not delete an editor's intervening work. */
                    if(e && !bc_matches(fs,local,0,hash,NULL))fs->unlink(fs->ctx,local); }
                if(e)break;
            } else { e=-ENOTSUP;break; }
            if(f->meta.type==FM_FILE) { free_frame(&frames[--depth]);continue; }
            struct listing l={0};e=fs->list(fs->ctx,f->source,FM_LIST_METADATA,collect,&l);f->entries=l.entries;f->count=l.count;f->phase=1;
        }
        if(!e && f->next<f->count) {
            if(depth==FM_DEPTH) { e=-ENAMETOOLONG;break; }
            const char *name=f->entries[f->next++].name;
            e=fm_join(frames[depth].source,f->source,name);if(!e)e=fm_join(frames[depth].target,f->target,name);if(!e)depth++;
        } else if(!e)free_frame(&frames[--depth]);
    }
    for(unsigned i=0;i<depth;i++)free_frame(&frames[i]);
    free(frames);free(local);return e;
}
int fm_briefcase_add(const struct fm_vfs *fs,const char *root,char *const *paths,unsigned count,const struct fm_send_callbacks *cb)
{
    if(!paths || !count || count>FM_BRIEFCASE_FILES)return -EINVAL;
    int shared=bc_absolute(root)?bc_shared(fs,root):-EINVAL;
    if(!shared)shared=bc_shared_create(fs,root);
    if(shared<0)return shared;
    if(shared)return bc_shared_add(fs,root,paths,count,cb);
    struct fm_briefcase *b=calloc(1,sizeof(*b));char *lock=malloc(FM_PATH);if(!b || !lock) { free(b);free(lock);return -ENOMEM; }
    int e=fm_briefcase_open(fs,root,1,b);int locked=0;if(!e) { e=bc_lock(fs,root,lock);locked=!e; }
    if(!e) { fm_briefcase_free(b);e=fm_briefcase_open(fs,root,0,b); }
    for(unsigned i=0;i<count && !e;i++) {
        if(!bc_absolute(paths[i]) || strlen(paths[i])>=FM_PATH || !bc_relative(fm_basename(paths[i])))e=-EINVAL;
        else { e=bc_ancestor(fs,paths[i]);if(!e)e=bc_import(fs,b,paths[i],fm_basename(paths[i]),cb); }
    }
    if(locked) { int c=fs->unlink(fs->ctx,lock);if(!e)e=c; }
    fm_briefcase_free(b);free(b);free(lock);return e;
}
struct bc_snapshot {
    uint64_t original,copy;
    int original_state,copy_state;
};
static int bc_inspect(const struct fm_vfs *fs,const struct fm_briefcase *b,unsigned index,enum fm_briefcase_state *state,struct bc_snapshot *snapshot,const struct fm_send_callbacks *cb)
{
    if(index>=b->count)return -EINVAL;
    const struct fm_briefcase_record *r=&b->records[index];char *local=malloc(FM_PATH);if(!local)return -ENOMEM;
    int e=bc_path(local,b->root,r->member);uint64_t original=0,copy=0;
    int a=e?e:bc_fingerprint(fs,r->source,&original,cb),c=e?e:bc_fingerprint(fs,local,&copy,cb);free(local);
    *snapshot=(struct bc_snapshot){original,copy,a,c};
    if(a==-ECANCELED || c==-ECANCELED)return -ECANCELED;
    if(a==-ENOMEM || c==-ENOMEM)return -ENOMEM;
    if((a && a!=-ENOENT) || (c && c!=-ENOENT)) { *state=FM_BC_UNAVAILABLE;return 0; }
    if(a && c)*state=FM_BC_BOTH_MISSING;else if(a)*state=FM_BC_ORPHAN;else if(c)*state=FM_BC_COPY_MISSING;
    else if(original==copy)*state=FM_BC_CURRENT;
    else if(original==r->baseline)*state=FM_BC_UPDATE_ORIGINAL;
    else if(copy==r->baseline)*state=FM_BC_UPDATE_COPY;else *state=FM_BC_CONFLICT;
    return 0;
}
int fm_briefcase_status(const struct fm_vfs *fs,const struct fm_briefcase *b,unsigned index,enum fm_briefcase_state *state,const struct fm_send_callbacks *cb)
{
    if(b->shared)return bc_shared_status(fs,b,index,state,cb);
    struct bc_snapshot snapshot;
    return bc_inspect(fs,b,index,state,&snapshot,cb);
}
const char *fm_briefcase_state_name(enum fm_briefcase_state state)
{
    static const char *const names[]={N_("Up to date"),N_("Update Briefcase copy"),N_("Update original"),N_("Both changed - choose a copy"),N_("Original unavailable (orphan)"),N_("Briefcase copy missing"),N_("Both copies missing"),N_("Unavailable (check access or media)")};
    return (unsigned)state<sizeof(names)/sizeof(*names)?_(names[state]):_("Unavailable");
}
struct bc_discovery {
    const struct fm_vfs *fs;
    struct fm_briefcase *b;
    const struct fm_send_callbacks *cb;
    char source[FM_PATH],member[FM_PATH],local[FM_PATH];
};
static int bc_discover_emit(const char *name,const struct fm_meta *meta,void *ctx)
{
    struct bc_discovery *d=ctx;(void)meta;
    if(!strcmp(name,".") || !strcmp(name,".."))return 0;
    if(!strcmp(name,BC_FILE) || !strcmp(name,BC_LOCK))return -EINVAL;
    char *paths=calloc(3,FM_PATH);if(!paths)return -ENOMEM;
    char *member=paths,*source=paths+FM_PATH,*local=paths+2*FM_PATH;
    int e=fm_join(member,d->member,name);
    if(!e && bc_member_index(d->b,member)>=0) { free(paths);return 0; }
    if(!e)e=fm_join(source,d->source,name);
    if(!e)e=fm_join(local,d->local,name);
    struct fm_meta a,b;int as=e?e:d->fs->stat_path(d->fs->ctx,source,&a),bs=e?e:d->fs->stat_path(d->fs->ctx,local,&b);
    if(!e && as && as!=-ENOENT)e=as;
    if(!e && bs && bs!=-ENOENT)e=bs;
    if(!e && as && bs)e=-ENOENT;
    unsigned directory=(!as?a.type:b.type)==FM_DIR;uint64_t ah=0,bh=0;
    if(!e && ((!as && a.type!=FM_FILE && a.type!=FM_DIR) || (!bs && b.type!=FM_FILE && b.type!=FM_DIR)))e=-ENOTSUP;
    if(!e && !as && !bs && a.type!=b.type)e=-EEXIST;
    if(!e && directory) {
        char *nested=malloc(FM_PATH);struct fm_meta m;if(!nested)e=-ENOMEM;
        const char *existing=as?local:source;
        if(!e)e=fm_join(nested,existing,BC_FILE);
        if(!e) { int n=d->fs->stat_path(d->fs->ctx,nested,&m);if(!n)e=-EINVAL;else if(n!=-ENOENT)e=n; }free(nested);
        if(!e && (as || bs))e=d->fs->mkdir(d->fs->ctx,as?source:local);
    } else if(!e) {
        if(!as)e=bc_fingerprint(d->fs,source,&ah,d->cb);
        if(!e && !bs)e=bc_fingerprint(d->fs,local,&bh,d->cb);
        if(!e && (as || bs)) {
            e=bc_copy(d->fs,as?local:source,as?source:local,as?bh:ah,-ENOENT,0,d->cb);
            if(!e) { if(as)ah=bh;else bh=ah; }
        }
    }
    /* Both independently created versions are related but retain a conflict;
     * neither is overwritten until a direction is chosen. */
    if(!e)e=bc_add_record(d->fs,d->b,source,member,directory,ah==bh?ah:UINT64_MAX);
    free(paths);return e;
}
static int bc_discover(const struct fm_vfs *fs,struct fm_briefcase *b,const char *selection,const struct fm_send_callbacks *cb)
{
    struct bc_discovery *d=calloc(1,sizeof(*d));if(!d)return -ENOMEM;d->fs=fs;d->b=b;d->cb=cb;int e=0;
    for(unsigned i=0;i<b->count && !e;i++) {
        if(!b->records[i].directory)continue;
        if(selection && !fm_beneath(b->records[i].member,selection))continue;
        strcpy(d->source,b->records[i].source);strcpy(d->member,b->records[i].member);e=bc_path(d->local,b->root,d->member);
        struct fm_meta a,c;if(e)break;
        int x=fs->stat_path(fs->ctx,d->source,&a),y=fs->stat_path(fs->ctx,d->local,&c);
        if(x==-ENOMEM || y==-ENOMEM) { e=-ENOMEM;break; }
        if(x || y)continue; /* Offline folder: retain its relationships/status. */
        if(a.type!=FM_DIR || c.type!=FM_DIR) { e=-EEXIST;break; }
        e=bc_cancel(cb);if(!e)e=fs->list(fs->ctx,d->source,FM_LIST_METADATA,bc_discover_emit,d);
        if(!e)e=fs->list(fs->ctx,d->local,FM_LIST_METADATA,bc_discover_emit,d);
    }
    free(d);return e;
}
int fm_briefcase_update(const struct fm_vfs *fs,const char *root,const struct fm_briefcase_record *expected,enum fm_briefcase_action action,const struct fm_send_callbacks *cb)
{
    if((unsigned)action>FM_BC_SPLIT)return -EINVAL;
    int shared=bc_absolute(root)?bc_shared(fs,root):-EINVAL;
    if(shared<0)return shared;
    if(shared)return bc_shared_update(fs,root,expected,action,cb);
    struct fm_briefcase *b=calloc(1,sizeof(*b));char *lock=malloc(FM_PATH),*local=malloc(FM_PATH);
    if(!b || !lock || !local) { free(b);free(lock);free(local);return -ENOMEM; }
    int e=bc_lock(fs,root,lock),locked=!e;if(!e)e=fm_briefcase_open(fs,root,0,b);
    char *selection=NULL;int subtree=0;unsigned index=0;
    if(!e && expected) {
        /* A different window can compact/reorder records or bind this member
         * to another original. Resolve the displayed pair only after reload,
         * with the lock held, before discovery or any file/metadata writes. */
        for(;index<b->count;index++)if(fm_same_path(expected->member,b->records[index].member))break;
        if(index==b->count || !fm_same_path(expected->source,b->records[index].source) ||
            expected->directory!=b->records[index].directory)e=-EBUSY;
        else { selection=strdup(b->records[index].member);if(!selection)e=-ENOMEM;
            subtree=b->records[index].directory; }
    }
    if(!e && action==FM_BC_UPDATE && (!expected || subtree))e=bc_discover(fs,b,selection,cb);
    unsigned begin=expected?index:0,end=!expected || subtree?b->count:index+1;
    for(unsigned i=begin;!e && i<end;i++) {
        struct fm_briefcase_record *r=&b->records[i];enum fm_briefcase_state state;
        if(selection && !fm_beneath(r->member,selection))continue;
        e=bc_cancel(cb);if(!e)e=bc_path(local,b->root,r->member);if(e)break;
        if(action==FM_BC_SPLIT) {
            char *member=strdup(r->member);if(!member) { e=-ENOMEM;break; }
            for(unsigned k=b->count;k-->0;)if(!expected || fm_beneath(b->records[k].member,member)) {
                memmove(b->records+k,b->records+k+1,(b->count-k-1)*sizeof(*r));b->count--;
            }
            free(member);e=bc_save(fs,b);break;
        }
        struct bc_snapshot snapshot;
        e=bc_inspect(fs,b,i,&state,&snapshot,cb);if(e)break;
        if(action==FM_BC_UPDATE && (state==FM_BC_CONFLICT || state==FM_BC_ORPHAN || state==FM_BC_COPY_MISSING || state==FM_BC_BOTH_MISSING || state==FM_BC_UNAVAILABLE)) {
            /* Never advance the common baseline for an unresolved pair,
             * including on repeated Update All. */
            if(!expected || subtree)continue;
            e=state==FM_BC_CONFLICT?-EEXIST:state==FM_BC_UNAVAILABLE?-EIO:-ENOENT;
            break;
        }
        const char *from=NULL,*to=NULL;
        if(action==FM_BC_KEEP_ORIGINAL || (action==FM_BC_UPDATE && state==FM_BC_UPDATE_COPY)) { from=r->source;to=local; }
        else if(action==FM_BC_KEEP_COPY || (action==FM_BC_UPDATE && state==FM_BC_UPDATE_ORIGINAL)) { from=local;to=r->source; }
        uint64_t hash=from==local?snapshot.copy:snapshot.original;
        if(r->directory) { if(from) { e=fs->mkdir(fs->ctx,to);if(e==-EEXIST) {
            struct fm_meta existing;e=fs->stat_path(fs->ctx,to,&existing);if(!e && existing.type!=FM_DIR)e=-ENOTDIR; } } }
        else {
            if(from)e=bc_copy(fs,from,to,hash,from==local?snapshot.original_state:snapshot.copy_state,
                from==local?snapshot.original:snapshot.copy,cb);
            else { e=bc_matches(fs,r->source,snapshot.original_state,snapshot.original,cb);
                if(!e)e=bc_matches(fs,local,snapshot.copy_state,snapshot.copy,cb); }
        }
        if(!e) { r->baseline=hash;e=bc_save(fs,b); }
    }
    if(locked) { int c=fs->unlink(fs->ctx,lock);if(!e)e=c; }
    fm_briefcase_free(b);free(b);free(lock);free(local);free(selection);return e;
}
/* A registered native client consumes an unsent RFC 2045/2046 .eml draft.
 * The OS never reports transmission merely because a compose window opened. */
int fm_mail_client(struct desk_launch_record *record,const char *draft)
{
    if(!draft || strchr(draft,'"'))return -EINVAL;
    char client[260],key[768],command[1024];uint32_t roots[]={W32R_HKCU,W32R_HKLM};int e=-ENOENT,found=0;
    for(unsigned i=0;i<2 && !found;i++) {
        e=fm_registry_root_get(roots[i],"Software\\Clients\\Mail","",client,sizeof(client));
        if(e==-ENOENT || (!e && !client[0]))continue;
        if(e)return e;
        found=1;
    }
    if(!found)return -ENOENT;
    if(strchr(client,'\\') || strchr(client,'/'))return -EINVAL;
    static const char *const verbs[]={"compose","open"};
    for(unsigned verb=0;verb<2;verb++)for(unsigned i=0;i<2;i++) {
        snprintf(key,sizeof(key),"Software\\Clients\\Mail\\%s\\shell\\%s\\command",client,verbs[verb]);
        e=op_command_root_get(roots[i],key,command,sizeof(command));if(e==-ENOENT)continue;if(e)return e;
        int placeholder=0;
        for(const char *p=command;*p;p++)if(*p=='%' && p[1]) {
            p++;if(*p=='1' || *p=='l' || *p=='L')placeholder=1;
        }
        if(!placeholder)break; /* This user's verb overrides the machine's
                               * verb; try the next verb, then DLLPath. */
        return fm_command_record(command,draft,record);
    }
    snprintf(key,sizeof(key),"Software\\Clients\\Mail\\%s",client);
    for(unsigned i=0;i<2;i++) {
        unsigned type=0;e=op_registry_string(roots[i],key,"DLLPath",command,sizeof(command),&type);
        if(e==-ENOENT)continue;
        if(e)return e;
        if(!command[0])return -EINVAL;
        e=fm_command_record("\"/System/Win32/sendmail.exe\" \"%1\"",draft,record);  /* l10n-ignore */
        return e?e:1; /* The helper re-reads the current client and consumes
                       * a selection manifest, never an .eml draft. */
    }
    return -ENOTSUP;
}
static int mail_headers(const struct fm_vfs *fs,int fd,const char *name,const char *boundary)
{
    const char *base=fm_basename(name);size_t n=strlen(base);if(n>=FM_NAME)return -ENAMETOOLONG;
    char *encoded=malloc(3*n+1),*header=malloc(512+5*n);
    if(!encoded || !header) { free(encoded);free(header);return -ENOMEM; }
    static const char hex[]="0123456789ABCDEF";unsigned bytes=0;
    for(unsigned i=0;i<n;i++) {
        unsigned c=(uint8_t)base[i];
        if((c>='a' && c<='z') || (c>='A' && c<='Z') || (c>='0' && c<='9') || c=='.' || c=='_' || c=='-')encoded[bytes++]=(char)c;
        else { encoded[bytes++]='%';encoded[bytes++]=hex[c>>4];encoded[bytes++]=hex[c&15]; }
    }
    encoded[bytes]=0;
    unsigned at=(unsigned)snprintf(header,512+5*n,"\r\n--%s\r\nContent-Type: application/octet-stream\r\nContent-Transfer-Encoding: base64\r\nContent-Disposition: attachment;\r\n ",boundary);
    if(bytes<=60)at+=(unsigned)snprintf(header+at,512+5*n-at,"filename*=UTF-8''%s",encoded);
    else {
        /* RFC 2231 continuations fold long values at token boundaries. Never
         * split a percent escape; decoding follows concatenation of sections. */
        unsigned offset=0,section=0;
        while(offset<bytes) {
            unsigned take=0;
            while(offset+take<bytes) {
                unsigned token=encoded[offset+take]=='%'?3:1;if(take+token>60)break;take+=token;
            }
            at+=(unsigned)snprintf(header+at,512+5*n-at,"filename*%u*=%s%.*s",section,section?"":"UTF-8''",(int)take,encoded+offset);  /* l10n-ignore */
            offset+=take;section++;
            if(offset<bytes) { memcpy(header+at,";\r\n ",4);at+=4; }
        }
    }
    memcpy(header+at,"\r\n\r\n",4);at+=4;int e=bc_write(fs,fd,header,at);free(encoded);free(header);return e;
}
int fm_mail_draft(const struct fm_vfs *fs,const char *folder,char *const *paths,unsigned count,char out[FM_PATH],const struct fm_send_callbacks *cb)
{
    out[0]=0;
    if(!paths || !bc_absolute(folder) || !count || count>FM_MAIL_ATTACHMENTS)return -EINVAL;
    struct fm_meta m;int e=0;
    for(unsigned i=0;i<count && !e;i++) { if(!bc_absolute(paths[i]))return -EINVAL;e=fs->stat_path(fs->ctx,paths[i],&m);if(!e && m.type!=FM_FILE)e=-EISDIR; }
    if(e)return e;
    e=fs->mkdir(fs->ctx,folder);if(e && e!=-EEXIST)return e;
    static unsigned serial;int fd=-EEXIST;unsigned id=0;
    for(unsigned i=0;i<128 && fd==-EEXIST;i++) {
        id=__atomic_add_fetch(&serial,1,__ATOMIC_RELAXED);int n=snprintf(out,FM_PATH,"%s/Message-%u.eml",folder,id);
        if(n<0 || n>=FM_PATH) { out[0]=0;return -ENAMETOOLONG; }
        fd=fs->open(fs->ctx,out,1);
    }
    if(fd<0) { out[0]=0;return fd; }
    char boundary[64],header[400];snprintf(boundary,sizeof(boundary),"=_CiukiSendTo_%u",id);
    int n=snprintf(header,sizeof(header),"To: \r\nSubject: Files from CiukiOS\r\nX-Unsent: 1\r\nMIME-Version: 1.0\r\nContent-Type: multipart/mixed; boundary=\"%s\"\r\n\r\n--%s\r\nContent-Type: text/plain; charset=UTF-8\r\n\r\nPlease see the attached files.\r\n",boundary,boundary);   /* l10n-ignore */
    e=bc_write(fs,fd,header,(unsigned)n);
    static const char b64[]="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    for(unsigned i=0;i<count && !e;i++) {
        struct fm_meta before,after;e=fs->stat_path(fs->ctx,paths[i],&before);if(e)break;
        int input=fs->open(fs->ctx,paths[i],0);if(input<0) { e=input;break; }
        e=mail_headers(fs,fd,paths[i],boundary);uint64_t total=0;
        while(!e) {
            e=bc_cancel(cb);if(e)break;
            uint8_t raw[57];unsigned used=0;
            while(used<sizeof(raw)) { int got=fs->read(fs->ctx,input,raw+used,sizeof(raw)-used);if(got==-EINTR)continue;
                if(got<0) { e=got;break; }if(!got)break;used+=(unsigned)got; }
            if(e || !used)break;
            total+=used;char line[78];unsigned at=0;
            for(unsigned j=0;j<used;j+=3) {
                unsigned remain=used-j,a=raw[j],b=remain>1?raw[j+1]:0,c=remain>2?raw[j+2]:0;
                line[at++]=b64[a>>2];line[at++]=b64[((a&3)<<4)|(b>>4)];line[at++]=remain>1?b64[((b&15)<<2)|(c>>6)]:'=';line[at++]=remain>2?b64[c&63]:'=';
            }
            line[at++]='\r';line[at++]='\n';e=bc_write(fs,fd,line,at);if(used<sizeof(raw))break;
        }
        int c=fs->close(fs->ctx,input);if(!e)e=c;if(!e)e=fs->stat_path(fs->ctx,paths[i],&after);
        if(!e && (before.dev!=after.dev || before.ino!=after.ino || before.size!=after.size || before.modified!=after.modified || total!=before.size))e=-EBUSY;
    }
    if(!e) { n=snprintf(header,sizeof(header),"\r\n--%s--\r\n",boundary);e=bc_write(fs,fd,header,(unsigned)n); }
    if(!e)e=fs->sync(fs->ctx,fd);
    int c=fs->close(fs->ctx,fd);if(!e)e=c;
    if(e) { fs->unlink(fs->ctx,out);out[0]=0; }return e;
}
/* fx-gap61 axr3: File > Send of Paint and WordPad (Windows 98 calls MAPISendDocuments on the default MAPI client). The one
 * document goes the Files Send To way: the registered Software\Clients\Mail client (HKCU before HKLM) gets an unsent draft
 * (or the Simple MAPI selection manifest) through the same command record. 0: `record` starts that client with `draft`
 * written; FM_MAIL_SEND_NATIVE: no usable Windows mail personality or no registered client, so CiukiOS Mail takes the file;
 * -errno: a client is registered but cannot be used (-ENOTSUP) or the draft failed; `draft` is then empty. */
int fm_mail_send(const struct fm_vfs *fs,const char *file,const char *folder,struct desk_launch_record *record,char draft[FM_PATH],const struct fm_send_callbacks *cb)
{
    draft[0]=0;
    if(!file || !bc_absolute(file))return -EINVAL;
    int route=fm_mail_client(record,"/draft.eml");
    if(route==-ENOENT || route==-ENOSYS || route==-EPIPE)return FM_MAIL_SEND_NATIVE;
    if(route<0)return route;
    char *paths[]={(char *)file};
    int e=route?fm_shell_selection_write(fs,paths,1,draft):fm_mail_draft(fs,folder,paths,1,draft,cb);
    if(e)return e;
    /* The registration may change while the draft is written: a creator cleans its own output on any later failure. */
    int current=fm_mail_client(record,draft);
    e=current<0?current:current!=route?-EAGAIN:0;
    if(!e && cb && cb->cancelled && cb->cancelled(cb->ctx))e=-ECANCELED;
    if(e) { fs->unlink(fs->ctx,draft);draft[0]=0; }
    return e;
}
