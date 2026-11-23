/* SPDX-License-Identifier: MIT
 * Native Briefcase relationships. RK-mobile chapter 19. The persisted format
 * is CiukiOS-specific; no Windows Briefcase database compatibility is implied. */
#include <unistd.h>
#include "l10n.h"
#include <signal.h>
#include "briefcase.h"
#include "../../src/kernel/include/ciuki/sha256.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#define BC_CHUNK 32768u
#define BC_BYTES BC_CATALOG_BYTES

static int safe(const char *p)
{
    if (!p || p[0]!='/' || !p[1] || strlen(p)>=FM_PATH || strpbrk(p,"\\:")) return 0;
    static const char *const reserved[]={"/dev","/proc","/sys"};
    for (unsigned i=0;i<3;i++) { size_t n=strlen(reserved[i]); if (!strncmp(p,reserved[i],n) && (!p[n] || p[n]=='/')) return 0; }
    for (const char *s=p+1;*s;) {
        size_t n=strcspn(s,"/");
        if (!n || (n==1 && *s=='.') || (n==2 && s[0]=='.' && s[1]=='.')) return 0;
        s+=n; if (*s && !*++s) return 0;
    }
    return 1;
}
static int parents(const struct fm_vfs *f,const char *path)
{
    if (!safe(path)) return -EINVAL;
    char p[FM_PATH]; strcpy(p,path);
    for (char *s=p+1;*s;s++) if (*s=='/') {
        *s=0; struct fm_meta m; int e=f->stat_path(f->ctx,p,&m); *s='/';
        if (e) return e;
        if (m.type!=FM_DIR) return -ENOTDIR;
    }
    return 0;
}
static int path_of(const struct briefcase *b,const char *name,char *p) { return fm_join(p,b->folder,name); }
static int same(const struct bc_stamp *a,const struct bc_stamp *b)
{ return a->size==b->size && !memcmp(a->hash,b->hash,32); }
/* fx-bigfolders round 2: a directory's names, of any number (4,096 of 766 bytes each before, grown one at a time):
 * one block of text that doubles and, when the listing is complete, a pointer per name, sorted. FM_LISTING_MAX only
 * keeps the count in range (above exFAT's 2,796,202 files in a folder). */
struct tree_names { char **names; unsigned count; char *text; size_t used,room; };
static void tree_free(struct tree_names *v) { free(v->names); free(v->text); memset(v,0,sizeof(*v)); }
static int tree_emit(const char *name,const struct fm_meta *m,void *ctx)
{
    (void)m; struct tree_names *v=ctx;
    if (fm_valid_name(name) || !strcmp(name,BC_CATALOG)) return -EINVAL;
    if (v->count==FM_LISTING_MAX) return -E2BIG;
    size_t n=strlen(name)+1;
    if (v->used+n>v->room) {
        size_t room=v->room ? v->room*2 : 1024; while (room<v->used+n) room*=2;
        char *text=realloc(v->text,room); if (!text) return -ENOMEM;
        v->text=text; v->room=room;
    }
    memcpy(v->text+v->used,name,n); v->used+=n; v->count++; return 0;
}
static int tree_order(const void *a,const void *b) { return strcmp(*(char *const *)a,*(char *const *)b); }
static int tree_list(const struct fm_vfs *f,const char *path,struct tree_names *v)
{
    memset(v,0,sizeof(*v)); if (!f->list) return -ENOSYS;
    int e=f->list(f->ctx,path,FM_LIST_NAMES_ONLY,tree_emit,v);
    if (!e && v->count && !(v->names=malloc((size_t)v->count*sizeof(*v->names)))) e=-ENOMEM;
    if (!e) {
        char *at=v->text;
        for (unsigned i=0;i<v->count;i++) { v->names[i]=at; at+=strlen(at)+1; }
        if (v->count>1) qsort(v->names,v->count,sizeof(*v->names),tree_order);
    }
    if (e) tree_free(v);
    return e;
}
static int checkpoint(struct briefcase *b)
{ return b->checkpoint ? b->checkpoint(b->checkpoint_ctx) : 0; }
static int tree_stamp(struct briefcase *b,const char *path,struct bc_stamp *out,unsigned depth)
{
    const struct fm_vfs *f=b->fs;
    if (depth==FM_DEPTH) return -E2BIG;
    int e=checkpoint(b);if(e)return e;
    e=parents(f,path); if (e) return e;
    struct fm_meta before,after; e=f->stat_path(f->ctx,path,&before); if (e) return e;
    if (before.type==FM_DIR) {
        struct tree_names v; e=tree_list(f,path,&v); if (e) return e;
        struct sha256_ctx h; sha256_init(&h); sha256_update(&h,"directory",10); out->size=0;
        for (unsigned i=0;!e && i<v.count;i++) {
            char child[FM_PATH]; struct bc_stamp s;
            e=fm_join(child,path,v.names[i]);
            if (!e) e=tree_stamp(b,child,&s,depth+1);
            if (!e && UINT64_MAX-out->size<s.size) e=-EFBIG;
            if (!e) { out->size+=s.size; sha256_update(&h,v.names[i],strlen(v.names[i])+1); sha256_update(&h,s.hash,32); }
        }
        tree_free(&v);
        if (!e) e=f->stat_path(f->ctx,path,&after);
        if (!e && (before.ino!=after.ino || before.dev!=after.dev || before.modified!=after.modified)) e=-EAGAIN;
        if (!e) sha256_final(&h,out->hash);
        return e;
    }
    if (before.type!=FM_FILE) return -EINVAL;
    int fd=f->open(f->ctx,path,0); if (fd<0) return fd;
    uint8_t *buf=malloc(BC_CHUNK); if (!buf) { f->close(f->ctx,fd); return -ENOMEM; }
    struct sha256_ctx hash; sha256_init(&hash); uint64_t n=0;
    for (;;) {
        e=checkpoint(b);if(e)break;
        int got=f->read(f->ctx,fd,buf,BC_CHUNK);
        if (got<0) { e=got; break; }
        if (!got) break;
        if ((unsigned)got>BC_CHUNK || (uint64_t)got>before.size-n) { e=-EAGAIN; break; }
        n+=(unsigned)got; sha256_update(&hash,buf,(size_t)got);
    }
    int end=f->close(f->ctx,fd); if (!e) e=end;
    if (!e) e=f->stat_path(f->ctx,path,&after);
    if (!e && (n!=before.size || before.size!=after.size || before.modified!=after.modified || before.ino!=after.ino || before.dev!=after.dev)) e=-EAGAIN;
    if (!e) { out->size=n; sha256_final(&hash,out->hash); }
    free(buf); return e;
}
static int stamp(struct briefcase *b,const char *p,struct bc_stamp *s) { return tree_stamp(b,p,s,0); }
/* Directory metadata is compared by type; each file has its own content hash.
 * A parent's recursive hash would incorrectly conflict on independent edits. */
static int relative_join(char *out,const char *root,const char *relative)
{
    int n=snprintf(out,FM_PATH,"%s/%s",root,relative);
    return n<0 || n>=FM_PATH ? -ENAMETOOLONG : 0;
}
static int member_order(const void *a,const void *b)
{ return strcmp(((const struct bc_member *)a)->path,((const struct bc_member *)b)->path); }
static int members_read(struct briefcase *b,const char *root,const char *relative,
                        struct bc_member **out,unsigned *count,unsigned depth)
{
    if (depth==FM_DEPTH) return -E2BIG;
    char path[FM_PATH]; int e=*relative ? relative_join(path,root,relative) : 0;
    if (!*relative) strcpy(path,root);
    if (e) return e;
    struct fm_meta meta; e=b->fs->stat_path(b->fs->ctx,path,&meta); if (e) return e;
    if (*relative) {
        if (*count==BC_MEMBERS) return -E2BIG;
        /* fx-bigfolders round 2: the array doubles (its room is the power of two at or above the count) */
        struct bc_member *v=*out;
        if (!(*count&(*count-1))) { v=realloc(*out,(size_t)(*count ? *count*2 : 1)*sizeof(*v)); if (!v) return -ENOMEM; *out=v; }
        struct bc_member *m=&v[(*count)++]; memset(m,0,sizeof(*m));
        strcpy(m->path,relative);m->type=meta.type;
        if (meta.type!=FM_FILE && meta.type!=FM_DIR) return -EINVAL;
        e=stamp(b,path,&m->stamp); if (e) return e;
        m->copy_stamp=m->stamp;
    }
    if (meta.type!=FM_DIR) return *relative ? 0 : -ENOTDIR;
    struct tree_names names; e=tree_list(b->fs,path,&names); if (e) return e;
    for (unsigned i=0;!e && i<names.count;i++) {
        char child[FM_PATH];
        if (*relative) e=fm_join(child,relative,names.names[i]); else strcpy(child,names.names[i]);
        if (!e) e=members_read(b,root,child,out,count,depth+1);
    }
    tree_free(&names); return e;
}
static int snapshot(struct briefcase *b,const char *path,struct bc_member **out,unsigned *count)
{
    *out=NULL;*count=0;int e=members_read(b,path,"",out,count,0);
    if (e) { free(*out);*out=NULL;*count=0; }
    else if (*count>1) qsort(*out,*count,sizeof(**out),member_order);
    return e;
}
static int member_path(const char *p)
{
    if (!*p || *p=='/' || strlen(p)>=FM_PATH || strpbrk(p,"\\:")) return 0;
    for (const char *s=p;*s;) {
        size_t n=strcspn(s,"/");
        if (!n || (n==1 && *s=='.') || (n==2 && s[0]=='.' && s[1]=='.')) return 0;
        if (n==strlen(BC_CATALOG) && !memcmp(s,BC_CATALOG,n)) return 0;
        s+=n;if (*s && !*++s) return 0;
    }
    return 1;
}
static int remove_tree(const struct fm_vfs *f,const char *p,unsigned depth)
{
    if (depth==FM_DEPTH) return -E2BIG;
    struct fm_meta m; int e=f->stat_path(f->ctx,p,&m); if (e) return e;
    if (m.type!=FM_DIR) return f->unlink(f->ctx,p);
    if (!f->rmdir) return -ENOSYS;
    struct tree_names v; e=tree_list(f,p,&v); if (e) return e;
    for (unsigned i=0;!e && i<v.count;i++) { char c[FM_PATH]; e=fm_join(c,p,v.names[i]); if (!e) e=remove_tree(f,c,depth+1); }
    tree_free(&v); return e ? e : f->rmdir(f->ctx,p);
}
static int io(const struct fm_vfs *f,int fd,void *data,unsigned n,int writing)
{
    uint8_t *p=data;
    while (n) {
        int got=writing ? f->write(f->ctx,fd,p,n) : f->read(f->ctx,fd,p,n);
        if (got<0) return got;
        if (!got || (unsigned)got>n) return -EIO;
        p+=got; n-=(unsigned)got;
    }
    return 0;
}
static int temp(const struct fm_vfs *f,const char *target,const char *suffix,char *out)
{
    for (unsigned i=0;i<100;i++) {
        int n=snprintf(out,FM_PATH,"%s.%s%u",target,suffix,i);
        if (n<0 || n>=FM_PATH) return -ENAMETOOLONG;
        int fd=f->open(f->ctx,out,1);
        if (fd!=-EEXIST) return fd;
    }
    return -EEXIST;
}
/* Callers recheck the target before entering this publisher. On filesystems
 * without replacement rename the backup keeps the old bytes recoverable. */
static int publish(const struct fm_vfs *f,const char *stage,const char *target)
{
    struct fm_meta m; int e=f->stat_path(f->ctx,target,&m);
    if (e==-ENOENT) return f->rename(f->ctx,stage,target);
    if (e) return e;
    if (m.type!=FM_FILE && m.type!=FM_DIR) return -EINVAL;
    char backup[FM_PATH]; int fd=temp(f,target,"bc-backup-",backup);
    if (fd<0) return fd;
    e=f->close(f->ctx,fd);
    if (!e) e=f->unlink(f->ctx,backup);
    if (!e) e=f->rename(f->ctx,target,backup);
    if (e) return e;
    e=f->rename(f->ctx,stage,target);
    if (e) { (void)f->rename(f->ctx,backup,target); return e; }
    /* A failed backup cleanup never invalidates the published copy. */
    (void)remove_tree(f,backup,0); return 0;
}
static uint32_t get32(const uint8_t *p) { return p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24; }
static void put32(uint8_t *p,uint32_t n) { for (unsigned i=0;i<4;i++) p[i]=(uint8_t)(n>>(i*8)); }
static int catalog_read(struct briefcase *b,int check)
{
    char p[FM_PATH]; int e=path_of(b,BC_CATALOG,p); if (e) return e;
    struct fm_meta m; e=b->fs->stat_path(b->fs->ctx,p,&m); if (e) return e;
    if (m.type!=FM_FILE || m.size<8 || m.size>BC_BYTES) return -EINVAL;
    uint8_t *raw=malloc((size_t)m.size); if (!raw) return -ENOMEM;
    int fd=b->fs->open(b->fs->ctx,p,0);
    if (fd<0) { free(raw); return fd; }
    e=io(b->fs,fd,raw,(unsigned)m.size,0);
    uint8_t extra; if (!e) { int n=b->fs->read(b->fs->ctx,fd,&extra,1); if (n) e=n<0 ? n : -EINVAL; }
    int end=b->fs->close(b->fs->ctx,fd); if (!e) e=end;
    uint8_t digest[32]; struct sha256_ctx h;
    /* An earlier Send To catalogue (Files provider, apps/files/sendto.inc). */
    if (!e && !memcmp(raw,"CIUKBC01",8)) e=-ENOTSUP;
    else if (!e && m.size<48) e=-EINVAL;
    if (!e) {
        sha256_init(&h); sha256_update(&h,raw,(size_t)m.size-32); sha256_final(&h,digest);
        if (memcmp(digest,raw+m.size-32,32)) e=-EINVAL;
    }
    if (!e && check) e=memcmp(digest,b->catalog_hash,32) ? -EAGAIN : 0;
    if (!e && !check) {
        unsigned count=get32(raw+8),version=get32(raw+12); size_t at=16;
        if (memcmp(raw,"CIUKIBC1",8) || count>BC_FILES || version>3) e=-EINVAL;
        for (unsigned i=0;!e && i<count;i++) {
            if (m.size-32-at<48) { e=-EINVAL; break; }
            unsigned nn=get32(raw+at),pn=get32(raw+at+4); struct bc_entry *r=&b->entries[i];
            r->base.size=get32(raw+at+8)|(uint64_t)get32(raw+at+12)<<32;
            memcpy(r->base.hash,raw+at+16,32); r->copy_base=r->base; at+=48;
            if (!nn || nn>=FM_NAME || !pn || pn>=FM_PATH || m.size-32-at<(uint64_t)nn+pn || memchr(raw+at,0,nn+pn)) { e=-EINVAL; break; }
            memcpy(r->name,raw+at,nn); r->name[nn]=0; at+=nn;
            memcpy(r->original,raw+at,pn); r->original[pn]=0; at+=pn;
            if (fm_valid_name(r->name) || r->name[0]=='.' || !safe(r->original) || fm_beneath(r->original,b->folder)) e=-EINVAL;
            for (unsigned j=0;j<i;j++) if (!strcasecmp(r->name,b->entries[j].name) || fm_same_path(r->original,b->entries[j].original)) e=-EINVAL;
        }
        if (!e && version) for (unsigned i=0;!e && i<count;i++) {
            struct bc_entry *r=&b->entries[i];
            if (m.size-32-at<8) { e=-EINVAL;break; }
            r->tree=(int)get32(raw+at);r->member_count=get32(raw+at+4);at+=8;
            if ((unsigned)r->tree>1 || r->member_count>BC_MEMBERS || (!r->tree && r->member_count)) { e=-EINVAL;break; }
            if (r->member_count) r->members=calloc(r->member_count,sizeof(*r->members));
            if (r->member_count && !r->members) { e=-ENOMEM;break; }
            for (unsigned j=0;!e && j<r->member_count;j++) {
                if (m.size-32-at<48) { e=-EINVAL;break; }
                struct bc_member *v=&r->members[j]; unsigned length=get32(raw+at);
                v->type=get32(raw+at+4);v->stamp.size=get32(raw+at+8)|(uint64_t)get32(raw+at+12)<<32;
                memcpy(v->stamp.hash,raw+at+16,32);v->copy_stamp=v->stamp;at+=48;
                if (!length || length>=FM_PATH || length>m.size-32-at || memchr(raw+at,0,length)) { e=-EINVAL;break; }
                memcpy(v->path,raw+at,length);v->path[length]=0;at+=length;
                if (!member_path(v->path) || (v->type!=FM_DIR && v->type!=FM_FILE) || (j && strcmp(r->members[j-1].path,v->path)>=0)) e=-EINVAL;
            }
        }
        /* v2: each replica's own synchronised state (NotifyReplica/SingleChangeHook). */
        if (!e && version>=2) for (unsigned i=0;!e && i<count;i++) {
            if (m.size-32-at<40) { e=-EINVAL;break; }
            struct bc_entry *r=&b->entries[i];
            r->copy_base.size=get32(raw+at)|(uint64_t)get32(raw+at+4)<<32;
            memcpy(r->copy_base.hash,raw+at+8,32);at+=40;
            if (version==2 && r->tree && (r->copy_base.size!=r->base.size || memcmp(r->copy_base.hash,r->base.hash,32))) e=-EINVAL;
        }
        /* v3: each folder member's Briefcase-copy baseline (per-file state). */
        if (!e && version>=3) for (unsigned i=0;!e && i<count;i++) for (unsigned j=0;!e && j<b->entries[i].member_count;j++) {
            if (m.size-32-at<40) { e=-EINVAL;break; }
            struct bc_member *v=&b->entries[i].members[j];
            v->copy_stamp.size=get32(raw+at)|(uint64_t)get32(raw+at+4)<<32;
            memcpy(v->copy_stamp.hash,raw+at+8,32);at+=40;
        }
        if (!e && at!=m.size-32) e=-EINVAL;
        if (!e) { b->count=count; memcpy(b->catalog_hash,digest,32); }
        /* A rejected catalogue leaves no partially loaded member arrays. */
        if (e) for (unsigned i=0;i<count && i<BC_FILES;i++) { free(b->entries[i].members);b->entries[i].members=NULL;b->entries[i].member_count=0; }
    }
    free(raw); return e;
}
static int catalog_save(struct briefcase *b)
{
    size_t bytes=48;
    for (unsigned i=0;i<b->count;i++) {
        const struct bc_entry *r=&b->entries[i];bytes+=56+strlen(r->name)+strlen(r->original);
        for (unsigned j=0;j<r->member_count;j++) bytes+=48+40+strlen(r->members[j].path);
        bytes+=40;
        if (bytes>BC_BYTES) return -E2BIG;
    }
    uint8_t *raw=calloc(1,bytes); if (!raw) return -ENOMEM;
    memcpy(raw,"CIUKIBC1",8); put32(raw+8,b->count);put32(raw+12,3); size_t at=16;
    for (unsigned i=0;i<b->count;i++) {
        const struct bc_entry *r=&b->entries[i]; unsigned nn=(unsigned)strlen(r->name),pn=(unsigned)strlen(r->original);
        put32(raw+at,nn); put32(raw+at+4,pn); put32(raw+at+8,(uint32_t)r->base.size); put32(raw+at+12,(uint32_t)(r->base.size>>32));
        memcpy(raw+at+16,r->base.hash,32); at+=48;
        memcpy(raw+at,r->name,nn); at+=nn; memcpy(raw+at,r->original,pn); at+=pn;
    }
    for (unsigned i=0;i<b->count;i++) {
        const struct bc_entry *r=&b->entries[i];put32(raw+at,(unsigned)r->tree);put32(raw+at+4,r->member_count);at+=8;
        for (unsigned j=0;j<r->member_count;j++) {
            const struct bc_member *v=&r->members[j];unsigned length=(unsigned)strlen(v->path);
            put32(raw+at,length);put32(raw+at+4,v->type);put32(raw+at+8,(uint32_t)v->stamp.size);put32(raw+at+12,(uint32_t)(v->stamp.size>>32));
            memcpy(raw+at+16,v->stamp.hash,32);at+=48;memcpy(raw+at,v->path,length);at+=length;
        }
    }
    for (unsigned i=0;i<b->count;i++) {
        const struct bc_entry *r=&b->entries[i];
        put32(raw+at,(uint32_t)r->copy_base.size);put32(raw+at+4,(uint32_t)(r->copy_base.size>>32));
        memcpy(raw+at+8,r->copy_base.hash,32);at+=40;
    }
    for (unsigned i=0;i<b->count;i++) for (unsigned j=0;j<b->entries[i].member_count;j++) {
        const struct bc_stamp *v=&b->entries[i].members[j].copy_stamp;
        put32(raw+at,(uint32_t)v->size);put32(raw+at+4,(uint32_t)(v->size>>32));memcpy(raw+at+8,v->hash,32);at+=40;
    }
    uint8_t digest[32]; sha256(raw,at,digest); memcpy(raw+at,digest,32); at+=32;
    char target[FM_PATH],stage[FM_PATH]; int e=path_of(b,BC_CATALOG,target),fd=-1;
    if (!e) { fd=temp(b->fs,target,"stage-",stage); if (fd<0) e=fd; }
    if (!e) e=io(b->fs,fd,raw,(unsigned)at,1);
    if (!e) e=b->fs->sync(b->fs->ctx,fd);
    if (fd>=0) { int end=b->fs->close(b->fs->ctx,fd); if (!e) e=end; }
    if (!e) e=publish(b->fs,stage,target);
    if (e && fd>=0) (void)b->fs->unlink(b->fs->ctx,stage);
    if (!e) memcpy(b->catalog_hash,digest,32);
    free(raw); return e;
}
/* A lock records its owning process. Never guess that an empty, malformed or
 * inaccessible lock is stale. Only ESRCH proves that its owner has exited. */
static int acquire(struct briefcase *b,const char *path)
{
    const struct fm_vfs *f=b->fs;
    int fd=f->open(f->ctx,path,1);
    if (fd==-EEXIST) {
        char recovery[FM_PATH];
        if (snprintf(recovery,sizeof(recovery),"%s.recover",path)>=(int)sizeof(recovery)) return -ENAMETOOLONG;
        int guard=f->open(f->ctx,recovery,1); if (guard<0) return -EBUSY;
        int e=f->close(f->ctx,guard); uint32_t owner=0; uint8_t record[8]={0};
        int old=e ? e : f->open(f->ctx,path,0);
        /* The Files provider's lock (sendto.inc) is "BCLK", pid, start time:
         * read its owner instead of taking the tag for a process number. */
        if (old>=0) {
            e=io(f,old,record,4,0);
            if (!e && !memcmp(record,"BCLK",4)) e=io(f,old,record+4,4,0);
            int end=f->close(f->ctx,old); if (!e) e=end;
            owner=!memcmp(record,"BCLK",4) ? get32(record+4) : get32(record);
        } else e=old;
        if (!e && owner>0 && owner<=INT32_MAX && kill((int)owner,0)<0 && errno==ESRCH) e=f->unlink(f->ctx,path);
        else e=-EBUSY;
        fd=e ? e : f->open(f->ctx,path,1);
        (void)f->unlink(f->ctx,recovery);
    }
    if (fd<0) return fd==-EEXIST ? -EBUSY : fd;
    uint32_t owner=(uint32_t)getpid(); int e=io(f,fd,&owner,sizeof(owner),1);
    if (!e) e=f->sync(f->ctx,fd);
    int end=f->close(f->ctx,fd); if (!e) e=end;
    if (e) (void)f->unlink(f->ctx,path);
    return e;
}
/* Publication moves the previous version aside before renaming the closed
 * stage. If power fails in that interval, restore the sole backup. An
 * ambiguous set is preserved and reported instead of choosing user data. */
static int recover(const struct fm_vfs *f,const char *target)
{
    struct fm_meta m; int e=f->stat_path(f->ctx,target,&m);
    if (!e) return 0;
    if (e!=-ENOENT) return e;
    char backup[FM_PATH]={0},p[FM_PATH]; unsigned found=0;
    for (unsigned i=0;i<100;i++) {
        if (snprintf(p,sizeof(p),"%s.bc-backup-%u",target,i)>=(int)sizeof(p)) return -ENAMETOOLONG;
        e=f->stat_path(f->ctx,p,&m);
        if (!e) { if (++found>1) return -EEXIST; strcpy(backup,p); }
        else if (e!=-ENOENT) return e;
    }
    return found ? f->rename(f->ctx,backup,target) : 0;
}
static int lock(struct briefcase *b,char *path)
{
    int e=path_of(b,".ciuki-briefcase.lock",path); if (e) return e;
    e=acquire(b,path); if (e) return e;
    if (!e) e=catalog_read(b,1);
    if (e) (void)b->fs->unlink(b->fs->ctx,path);
    return e;
}
void bc_close(struct briefcase *b) {
    if (b->entries) for (unsigned i=0;i<BC_FILES;i++) free(b->entries[i].members);
    free(b->entries); memset(b,0,sizeof(*b));
}
/* An earlier Send To catalogue (Files provider, apps/files/sendto.inc):
 * "CIUKBC01", count, then records of source[FM_PATH], member[FM_PATH], an
 * FNV-1a 64 content baseline and a directory flag. Its baseline says which
 * side was last synchronised; each side then gets the SHA-256 state of v3. */
#define BC_FILES_RECORD (2u*FM_PATH+16u)
static int files_fingerprint(struct briefcase *b,const char *path,uint64_t *out)
{
    const struct fm_vfs *f=b->fs;struct fm_meta m;int e=f->stat_path(f->ctx,path,&m);if(e)return e;
    if(m.type==FM_DIR){*out=0;return 0;}
    if(m.type!=FM_FILE)return -EINVAL;
    int fd=f->open(f->ctx,path,0);if(fd<0)return fd;
    uint8_t *buf=malloc(BC_CHUNK);if(!buf){f->close(f->ctx,fd);return -ENOMEM;}
    uint64_t h=UINT64_C(1469598103934665603),total=0;
    for(;;) {
        int n=f->read(f->ctx,fd,buf,BC_CHUNK);if(n<0){e=n;break;}if(!n)break;
        for(int i=0;i<n;i++){h^=buf[i];h*=UINT64_C(1099511628211);}total+=(unsigned)n;
    }
    for(unsigned i=0;i<8;i++){h^=(uint8_t)(total>>(8*i));h*=UINT64_C(1099511628211);}
    f->close(f->ctx,fd);free(buf);if(!e)*out=h;return e;
}
static const struct bc_stamp bc_unknown={UINT64_MAX,{0}};
/* The synchronised state of one pair from its FNV baseline: the side that
 * still matches it; else equal contents; else unknown (a conflict). */
static void files_baseline(struct briefcase *b,const char *original,const char *copy,uint64_t baseline,
                           struct bc_stamp *base,int *original_clean,int *copy_clean)
{
    uint64_t fo=0,fc=0;struct bc_stamp so,sc;
    int oe=files_fingerprint(b,original,&fo),ce=files_fingerprint(b,copy,&fc);
    int so_ok=!oe && !stamp(b,original,&so),sc_ok=!ce && !stamp(b,copy,&sc);
    *original_clean=so_ok && fo==baseline;*copy_clean=sc_ok && fc==baseline;
    if(*copy_clean)*base=sc;
    else if(*original_clean)*base=so;
    else if(so_ok && sc_ok && same(&so,&sc)) { *base=so;*original_clean=*copy_clean=1; }
    else *base=bc_unknown;
}
static int convert_files_catalogue(struct briefcase *b,const char *catalog)
{
    const struct fm_vfs *f=b->fs;struct fm_meta m;int e=f->stat_path(f->ctx,catalog,&m);if(e)return e;
    /* fx-bigfolders round 2: CIUKBC01 is 12 bytes and one BC_FILES_RECORD per file, read whole: no count limit of its
     * own (4,096 records before). The only guard is the arithmetic of that read: the size as an int (io, the VFS read). */
    if(m.size<12)return -EINVAL;
    if(m.size>INT32_MAX)return -E2BIG;
    uint8_t *raw=malloc((size_t)m.size);if(!raw)return -ENOMEM;
    int fd=f->open(f->ctx,catalog,0);if(fd<0){free(raw);return fd;}
    e=io(f,fd,raw,(unsigned)m.size,0);int end=f->close(f->ctx,fd);if(!e)e=end;
    unsigned count=e ? 0 : get32(raw+8);
    if(!e && (memcmp(raw,"CIUKBC01",8) || m.size!=12+(uint64_t)count*BC_FILES_RECORD))e=-EINVAL;
    char (*paths)[FM_PATH]=malloc(3*sizeof(*paths));if(!paths && !e)e=-ENOMEM;
    for(unsigned i=0;!e && i<count;i++) {
        const uint8_t *p=raw+12+(size_t)i*BC_FILES_RECORD;
        if(!memchr(p,0,FM_PATH) || !memchr(p+FM_PATH,0,FM_PATH)) { e=-EINVAL;break; }
        const char *source=(const char *)p,*member=(const char *)p+FM_PATH;
        if(strchr(member,'/'))continue;                         /* a folder's file: below */
        if(b->count==BC_FILES) { e=-E2BIG;break; }
        if(!safe(source) || fm_valid_name(member) || member[0]=='.' || fm_beneath(source,b->folder)) { e=-EINVAL;break; }
        for(unsigned j=0;j<b->count;j++)if(!strcasecmp(member,b->entries[j].name) || fm_same_path(source,b->entries[j].original))e=-EINVAL;
        if(e)break;
        struct bc_entry *r=&b->entries[b->count];memset(r,0,sizeof(*r));
        strcpy(r->name,member);strcpy(r->original,source);
        e=path_of(b,member,paths[0]);if(e)break;
        uint64_t baseline=get32(p+2*FM_PATH)|(uint64_t)get32(p+2*FM_PATH+4)<<32;
        r->tree=!!get32(p+2*FM_PATH+8);
        if(!r->tree) {
            int oc,cc;files_baseline(b,source,paths[0],baseline,&r->base,&oc,&cc);r->copy_base=r->base;
            b->count++;continue;
        }
        /* Folder files: their own records; each pair gets its state. */
        int all_o=1,all_c=1;size_t n=strlen(member);
        for(unsigned k=0;!e && k<count;k++) {
            const uint8_t *q=raw+12+(size_t)k*BC_FILES_RECORD;const char *qm=(const char *)q+FM_PATH;
            if(!memchr(q,0,FM_PATH) || !memchr(q+FM_PATH,0,FM_PATH) || strncmp(qm,member,n) || qm[n]!='/')continue;
            if(!member_path(qm+n+1) || r->member_count==BC_MEMBERS) { e=-EINVAL;break; }
            struct bc_member *v=r->members;   /* doubles, as members_read */
            if(!(r->member_count&(r->member_count-1))) { v=realloc(r->members,(size_t)(r->member_count ? r->member_count*2 : 1)*sizeof(*v));if(!v){e=-ENOMEM;break;} }
            r->members=v;v=&v[r->member_count++];memset(v,0,sizeof(*v));strcpy(v->path,qm+n+1);
            v->type=get32(q+2*FM_PATH+8) ? FM_DIR : FM_FILE;
            uint64_t qb=get32(q+2*FM_PATH)|(uint64_t)get32(q+2*FM_PATH+4)<<32;
            e=relative_join(paths[1],source,v->path);if(!e)e=relative_join(paths[2],paths[0],v->path);if(e)break;
            int oc=1,cc=1;
            if(v->type==FM_FILE)files_baseline(b,paths[1],paths[2],qb,&v->stamp,&oc,&cc);
            else if(stamp(b,paths[2],&v->stamp) && stamp(b,paths[1],&v->stamp))v->stamp=bc_unknown;
            v->copy_stamp=v->stamp;all_o&=oc;all_c&=cc;
        }
        if(e)break;
        if(r->member_count>1)qsort(r->members,r->member_count,sizeof(*r->members),member_order);
        if(all_o && stamp(b,source,&r->base))r->base=bc_unknown;
        else if(!all_o)r->base=bc_unknown;
        if(all_c && stamp(b,paths[0],&r->copy_base))r->copy_base=bc_unknown;
        else if(!all_c)r->copy_base=bc_unknown;
        b->count++;
    }
    /* The old catalogue stays beside the new one as its backup. */
    char *backup=paths ? paths[1] : NULL;
    if(!e && snprintf(backup,FM_PATH,"%s.files-backup",catalog)>=FM_PATH)e=-ENAMETOOLONG;
    if(!e){struct fm_meta old;int r=f->stat_path(f->ctx,backup,&old);if(!r)e=-EEXIST;else if(r!=-ENOENT)e=r;}
    if(!e)e=f->rename(f->ctx,catalog,backup);
    if(!e){e=catalog_save(b);if(e)(void)f->rename(f->ctx,backup,catalog);}
    if(e){for(unsigned i=0;i<BC_FILES;i++){free(b->entries[i].members);memset(&b->entries[i],0,sizeof(b->entries[i]));}b->count=0;}
    free(paths);free(raw);return e;
}
int bc_open(struct briefcase *b,const struct fm_vfs *fs,const char *folder,int create)
{
    if (!fs || !fs->stat_path || !fs->open || !fs->read || !fs->write || !fs->sync || !fs->close || !fs->rename || !fs->unlink || !safe(folder)) return -EINVAL;
    memset(b,0,sizeof(*b)); b->fs=fs; strcpy(b->folder,folder);
    int e=parents(fs,folder); struct fm_meta m;
    if (!e) e=fs->stat_path(fs->ctx,folder,&m);
    if (!e && m.type!=FM_DIR) e=-ENOTDIR;
    /* A Briefcase may never be created/opened beneath another Briefcase. */
    char parent[FM_PATH]; strcpy(parent,folder);
    for (char *s=parent+1;!e && *s;s++) if (*s=='/') {
        *s=0; char p[FM_PATH]; e=fm_join(p,parent,BC_CATALOG); *s='/';
        if (!e) { int r=fs->stat_path(fs->ctx,p,&m); if (!r) e=-EINVAL; else if (r!=-ENOENT) e=r; }
    }
    if (!e) { b->entries=calloc(BC_FILES,sizeof(*b->entries)); if (!b->entries) e=-ENOMEM; }
    char guard[FM_PATH]; int held=0;
    if (!e) {
        e=path_of(b,".ciuki-briefcase.lock",guard);
        if (!e) e=acquire(b,guard);
        if (!e) held=1;
    }
    if (!e) {
        e=path_of(b,BC_CATALOG,parent);
        if (!e) e=recover(fs,parent);
        if (!e) e=catalog_read(b,0);
        if (e==-ENOTSUP) { e=convert_files_catalogue(b,parent); if (!e) b->converted=1; }
        if (e==-ENOENT && create) {
            char path[FM_PATH]; e=path_of(b,BC_CATALOG,path);
            int fd=e ? e : fs->open(fs->ctx,path,1);
            if (fd<0) e=fd;
            else {
                uint8_t h[48]={0}; memcpy(h,"CIUKIBC1",8); sha256(h,16,h+16); e=io(fs,fd,h,sizeof(h),1);
                if (!e) e=fs->sync(fs->ctx,fd);
                int end=fs->close(fs->ctx,fd); if (!e) e=end;
                if (e) (void)fs->unlink(fs->ctx,path); else e=catalog_read(b,0);
            }
        }
    }
    for (unsigned i=0;!e && i<b->count;i++) {
        e=path_of(b,b->entries[i].name,parent);
        if (!e) e=recover(fs,parent);
        /* The portable catalogue remains usable while an original volume is
         * offline or inaccessible. Refresh reports that original's error. */
        if (!e) (void)recover(fs,b->entries[i].original);
    }
    if (held) (void)fs->unlink(fs->ctx,guard);
    if (e) bc_close(b);
    return e;
}
static int pair(struct briefcase *b,unsigned i,struct bc_stamp *o,struct bc_stamp *c)
{
    struct bc_entry *r=&b->entries[i]; char copy[FM_PATH]; int e=path_of(b,r->name,copy); if (e) return e;
    int oe=stamp(b,r->original,o);if(oe==-ECANCELED)return oe;
    int ce=stamp(b,copy,c);if(ce==-ECANCELED)return ce;
    r->error=0;
    if (oe==-ENOENT) r->status=BC_ORIGINAL_MISSING;
    else if (oe || (ce && ce!=-ENOENT)) { r->status=BC_UNAVAILABLE; r->error=oe ? oe : ce; }
    else if (ce==-ENOENT) r->status=BC_COPY_MISSING;
    else if (same(o,c)) r->status=BC_CURRENT;
    else if (same(o,&r->base) && same(c,&r->copy_base)) r->status=BC_CURRENT; /* replicas that differ by design */
    else if (same(o,&r->base)) r->status=BC_TO_ORIGINAL;
    else if (same(c,&r->copy_base)) r->status=BC_FROM_ORIGINAL;
    else r->status=BC_CONFLICT;
    return 0;
}
int bc_refresh(struct briefcase *b)
{
    if (!b->entries) return -EINVAL;
    for (unsigned i=0;i<b->count;i++) { struct bc_stamp o,c; int e=pair(b,i,&o,&c); if (e) return e; }
    return 0;
}
static int copy_file(struct briefcase *,const char *,const char *,const struct bc_stamp *,const struct bc_stamp *,int);
static int copy_directory(struct briefcase *b,const char *source,const char *target,unsigned depth)
{
    if (depth==FM_DEPTH) return -E2BIG;
    const struct fm_vfs *f=b->fs;
    struct tree_names v; int e=tree_list(f,source,&v); if (e) return e;
    for (unsigned i=0;!e && i<v.count;i++) {
        char from[FM_PATH],to[FM_PATH]; struct bc_stamp s;
        e=fm_join(from,source,v.names[i]); if (!e) e=fm_join(to,target,v.names[i]);
        if (!e) e=stamp(b,from,&s);
        struct fm_meta m; if (!e) e=f->stat_path(f->ctx,from,&m);
        if (!e && m.type==FM_DIR) {
            if (!f->mkdir) e=-ENOSYS;
            else { e=f->mkdir(f->ctx,to); if (!e) e=copy_directory(b,from,to,depth+1); }
        } else if (!e) e=copy_file(b,from,to,&s,NULL,0);
    }
    tree_free(&v); return e;
}
static int copy_file(struct briefcase *b,const char *source,const char *target,const struct bc_stamp *expected,const struct bc_stamp *dest,int exists)
{
    const struct fm_vfs *f=b->fs; int e=parents(f,target); if (e) return e;
    char stage[FM_PATH]; int out=temp(f,target,"bc-stage-",stage); if (out<0) return out;
    struct fm_meta meta; e=f->stat_path(f->ctx,source,&meta);
    if (!e && meta.type==FM_DIR) {
        e=f->close(f->ctx,out);
        if (!e) e=f->unlink(f->ctx,stage);
        if (!e) e=f->mkdir ? f->mkdir(f->ctx,stage) : -ENOSYS;
        if (!e) e=copy_directory(b,source,stage,0);
        struct bc_stamp now;
        if (!e) { e=stamp(b,stage,&now); if (!e && !same(&now,expected)) e=-EAGAIN; }
        if (!e) { e=stamp(b,source,&now); if (!e && !same(&now,expected)) e=-EAGAIN; }
        if (!e) {
            int r=stamp(b,target,&now);
            e=exists ? (r ? r : same(&now,dest) ? 0 : -EAGAIN) : r==-ENOENT ? 0 : r ? r : -EEXIST;
        }
        if (!e) e=publish(f,stage,target);
        if (e) (void)remove_tree(f,stage,0);
        return e;
    }
    if (e || meta.type!=FM_FILE) { f->close(f->ctx,out); f->unlink(f->ctx,stage); return e ? e : -EINVAL; }
    int in=f->open(f->ctx,source,0); if (in<0) e=in;
    uint8_t *buf=malloc(BC_CHUNK); if (!buf && !e) e=-ENOMEM;
    uint64_t n=0; struct sha256_ctx h; sha256_init(&h);
    while (!e) {
        e=checkpoint(b);if(e)break;
        int got=f->read(f->ctx,in,buf,BC_CHUNK); if (got<0) { e=got; break; } if (!got) break;
        if ((unsigned)got>BC_CHUNK || (uint64_t)got>expected->size-n) { e=-EAGAIN; break; }
        n+=(unsigned)got; sha256_update(&h,buf,(size_t)got); e=io(f,out,buf,(unsigned)got,1);
    }
    uint8_t hash[32]; sha256_final(&h,hash);
    if (!e && (n!=expected->size || memcmp(hash,expected->hash,32))) e=-EAGAIN;
    if (in>=0) { int end=f->close(f->ctx,in); if (!e) e=end; }
    if (!e) e=f->sync(f->ctx,out);
    int end=f->close(f->ctx,out); if (!e) e=end;
    struct bc_stamp now;
    if (!e) { e=stamp(b,source,&now); if (!e && !same(&now,expected)) e=-EAGAIN; }
    if (!e) {
        int r=stamp(b,target,&now);
        if (exists) e=r ? r : same(&now,dest) ? 0 : -EAGAIN;
        else if (r!=-ENOENT) e=r ? r : -EEXIST;
    }
    if (!e) e=publish(f,stage,target);
    if (e) (void)f->unlink(f->ctx,stage);
    free(buf); return e;
}
/* Plan the entire reconciliation in a private tree before changing either
 * location. Independent edits commute; a choice applies only to conflicting
 * members, never to other files in the selected folder. */
static const struct bc_member *member_find(const struct bc_member *v,unsigned n,const char *path)
{
    unsigned lo=0,hi=n;
    while (lo<hi) { unsigned mid=lo+(hi-lo)/2;int c=strcmp(v[mid].path,path);if(c<0)lo=mid+1;else hi=mid; }
    return lo<n && !strcmp(v[lo].path,path) ? &v[lo] : NULL;
}
static int member_same(const struct bc_member *a,const struct bc_member *b)
{ return !a || !b ? a==b : a->type==b->type && same(&a->stamp,&b->stamp); }
static __attribute__((noinline)) int reconcile_file(struct briefcase *b,const char *original,const char *copy,
                          const char *target,const struct bc_stamp *o,const struct bc_stamp *c)
{
    if(!b->reconcile)return -ENOSYS;
    const struct fm_vfs *f=b->fs;
    char (*paths)[FM_PATH]=malloc(4*sizeof(*paths));if(!paths)return -ENOMEM;
    char *work=paths[0],*a=paths[1],*other=paths[2],*out=paths[3];
    int fd=temp(f,target,"bc-reconcile-",work);if(fd<0){free(paths);return fd;}
    int e=f->close(f->ctx,fd);if(!e)e=f->unlink(f->ctx,work);
    if(!e)e=f->mkdir?f->mkdir(f->ctx,work):-ENOSYS;
    struct bc_stamp merged,now;
    /* BindToObject on an input file moniker resolves its class by extension. */
    const char *ext=strrchr(fm_basename(original),'.');if(!ext)ext="";
    char name[FM_NAME];int n=snprintf(name,sizeof(name),"original%s",ext);
    if(!e && (n<0||(size_t)n>=sizeof(name)))e=-ENAMETOOLONG;
    if(!e)e=fm_join(a,work,name);
    n=snprintf(name,sizeof(name),"portable%s",ext);
    if(!e && (n<0||(size_t)n>=sizeof(name)))e=-ENAMETOOLONG;
    if(!e)e=fm_join(other,work,name);
    n=snprintf(name,sizeof(name),"result%s",ext);
    if(!e && (n<0||(size_t)n>=sizeof(name)))e=-ENAMETOOLONG;
    if(!e)e=fm_join(out,work,name);
    if(!e)e=copy_file(b,original,a,o,NULL,0);
    if(!e)e=copy_file(b,copy,other,c,NULL,0);
    if(!e)e=b->reconcile(b->reconcile_ctx,original,a,other,out);
    if(!e)e=checkpoint(b);
    if(!e)e=stamp(b,out,&merged);
    if(!e){e=stamp(b,original,&now);if(!e&&!same(&now,o))e=-EAGAIN;}
    if(!e){e=stamp(b,copy,&now);if(!e&&!same(&now,c))e=-EAGAIN;}
    if(!e) {
        if(!strcmp(target,copy)) {
            e=copy_file(b,out,original,&merged,o,1);
            if(!e)e=copy_file(b,out,copy,&merged,c,1);
        } else e=copy_file(b,out,target,&merged,NULL,0);
    }
    /* A failed helper can never publish its partially written result. */
    int cleanup=remove_tree(f,work,0);if(!e && cleanup)e=cleanup;
    free(paths);return e;
}
/* Private work directory beside target holding extension-preserving
 * snapshots: BindToObject on a file moniker resolves the class by extension. */
static int hook_open(struct briefcase *b,const char *target,const char *document,char (*paths)[FM_PATH],
                     const char *const *names,unsigned n)
{
    const struct fm_vfs *f=b->fs;char *work=paths[0];
    int fd=temp(f,target,"bc-hook-",work);if(fd<0)return fd;
    int e=f->close(f->ctx,fd);if(!e)e=f->unlink(f->ctx,work);
    if(!e)e=f->mkdir?f->mkdir(f->ctx,work):-ENOSYS;
    if(e)return e;
    const char *ext=strrchr(fm_basename(document),'.');if(!ext)ext="";
    for(unsigned i=0;!e && i<n;i++) {
        char name[FM_NAME];int k=snprintf(name,sizeof(name),"%s%s",names[i],ext);
        if(k<0||(size_t)k>=sizeof(name))e=-ENAMETOOLONG;
        if(!e)e=fm_join(paths[i+1],work,name);
    }
    if(e)(void)remove_tree(f,work,0);
    return e;
}
/* SingleChangeHook (IReconcilableObject::Reconcile, RECONCILEF_ONLYYOUWERECHANGED
 * | RECONCILEF_YOUMAYDOTHEUPDATES). The reconciler updates a private snapshot
 * of the unchanged replica; it is published only if both live replicas still
 * match the observation that selected the direction. -ENOSYS: bit copy. */
static __attribute__((noinline)) int propagate_file(struct briefcase *b,const char *document,const char *changed,
    const char *unchanged,const struct bc_stamp *cs,const struct bc_stamp *us,struct bc_stamp *result,const char *target)
{
    if(!b->propagate)return -ENOSYS;
    char (*paths)[FM_PATH]=malloc(3*sizeof(*paths));if(!paths)return -ENOMEM;
    static const char *const names[]={"changed","unchanged"};
    int e=hook_open(b,unchanged,document,paths,names,2);
    if(e){free(paths);return e;}
    e=copy_file(b,changed,paths[1],cs,NULL,0);
    if(!e)e=copy_file(b,unchanged,paths[2],us,NULL,0);
    if(!e)e=b->propagate(b->reconcile_ctx,document,paths[1],paths[2]);
    if(!e)e=checkpoint(b);
    struct bc_stamp now;
    if(!e)e=stamp(b,paths[2],result);
    if(!e){e=stamp(b,changed,&now);if(!e&&!same(&now,cs))e=-EAGAIN;}
    if(!e){e=stamp(b,unchanged,&now);if(!e&&!same(&now,us))e=-EAGAIN;}
    /* A folder member goes to its replica's private stage; a file is published. */
    if(!e)e=target ? copy_file(b,paths[2],target,result,NULL,0) : copy_file(b,paths[2],unchanged,result,us,1);
    int cleanup=remove_tree(b->fs,paths[0],0);if(!e && cleanup)e=cleanup;
    free(paths);return e;
}
/* INotifyReplica::YouAreAReplica for one replica. Persisted object state is
 * written to a private output and published against the observed replica.
 * Returns 0 (state saved, *result updated), 1 (nothing saved) or -errno. */
static __attribute__((noinline)) int notify_file(struct briefcase *b,const char *document,const char *replica,
    const char *other,const struct bc_stamp *rs,struct bc_stamp *result)
{
    *result=*rs;
    if(!b->notify)return -ENOSYS;
    char (*paths)[FM_PATH]=malloc(3*sizeof(*paths));if(!paths)return -ENOMEM;
    static const char *const names[]={"replica","result"};
    int e=hook_open(b,replica,document,paths,names,2);
    if(e){free(paths);return e;}
    e=copy_file(b,replica,paths[1],rs,NULL,0);
    int saved=0;
    if(!e) { e=b->notify(b->reconcile_ctx,document,paths[1],other,paths[2]);if(e==1)e=0;else if(!e)saved=1; }
    if(!e)e=checkpoint(b);
    if(!e && saved)e=stamp(b,paths[2],result);
    if(!e && saved)e=copy_file(b,paths[2],replica,result,rs,1);
    int cleanup=remove_tree(b->fs,paths[0],0);if(!e && cleanup)e=cleanup;
    free(paths);
    if(e)*result=*rs;
    return e ? e : saved ? 0 : 1;
}
/* Each file of a folder is a replica pair of its own (catalogue v3): both
 * replicas are notified and keep whatever state their object saves. */
static int notify_members(struct briefcase *b,struct bc_entry *r,const char *copy)
{
    int first=0;
    for(unsigned i=0;i<r->member_count;i++) {
        struct bc_member *m=&r->members[i];
        if(m->type!=FM_FILE)continue;
        char *paths=malloc(2*FM_PATH);if(!paths)return -ENOMEM;
        int e=relative_join(paths,r->original,m->path);
        if(!e)e=relative_join(paths+FM_PATH,copy,m->path);
        struct bc_stamp next;
        if(!e) { e=notify_file(b,paths,paths,paths+FM_PATH,&m->stamp,&next); if(!e)m->stamp=next; }
        if(e==1 || e==-ENOSYS)e=0;
        if(!e) { e=notify_file(b,paths,paths+FM_PATH,paths,&m->copy_stamp,&next); if(!e)m->copy_stamp=next; }
        free(paths);
        if(e==1 || e==-ENOSYS)e=0;
        if(e==-ECANCELED)return e;
        if(e && !first)first=e;
    }
    return first;
}
/* One replica's view of a folder member against its own baseline. */
static int side_same(const struct bc_member *now,const struct bc_member *base,int copy_side)
{
    if(!now || !base)return now==base;
    return now->type==base->type && same(&now->stamp,copy_side ? &base->copy_stamp : &base->stamp);
}
static int stage_put(struct briefcase *b,const char *root,const char *name,const struct bc_stamp *s,const char *stage)
{
    char *paths=malloc(2*FM_PATH);if(!paths)return -ENOMEM;
    int e=relative_join(paths,root,name);if(!e)e=relative_join(paths+FM_PATH,stage,name);
    if(!e)e=copy_file(b,paths,paths+FM_PATH,s,NULL,0);
    free(paths);return e;
}
static int stage_dir(struct briefcase *b,const char *stage,const char *name)
{
    char *path=malloc(FM_PATH);if(!path)return -ENOMEM;
    int e=relative_join(path,stage,name);if(!e)e=b->fs->mkdir ? b->fs->mkdir(b->fs->ctx,path) : -ENOSYS;
    free(path);return e;
}
static int stage_open(struct briefcase *b,const char *beside,char *stage)
{
    const struct fm_vfs *f=b->fs;int fd=temp(f,beside,"bc-merge-",stage);if(fd<0)return fd;
    int e=f->close(f->ctx,fd);if(!e)e=f->unlink(f->ctx,stage);if(!e)e=f->mkdir ? f->mkdir(f->ctx,stage) : -ENOSYS;
    return e;
}
/* Plans every member in two private trees, one per replica, before changing
 * either location. Each file follows its own pair rules: unchanged replicas
 * keep their own bytes (they may differ by design), a one-sided change goes
 * to the other side (through SingleChangeHook when registered), conflicts
 * take the choice or the registered reconciler; other members never follow
 * a choice. */
static __attribute__((noinline)) int merge_directory(struct briefcase *b,struct bc_entry *r,const char *copy,
                           const struct bc_stamp *original_stamp,const struct bc_stamp *copy_stamp,enum bc_choice choice)
{
    struct bc_member *o=NULL,*c=NULL,*mo=NULL,*mc=NULL;unsigned on=0,cn=0,mon=0,mcn=0;
    const struct fm_vfs *f=b->fs;int e=snapshot(b,r->original,&o,&on);
    if (!e) e=snapshot(b,copy,&c,&cn);
    char (*stage)[FM_PATH]=malloc(3*sizeof(*stage));int staged[2]={0,0};
    if (!stage && !e) e=-ENOMEM;
    if (!e) { e=stage_open(b,r->original,stage[0]);staged[0]=!e; }
    if (!e) { e=stage_open(b,copy,stage[1]);staged[1]=!e; }
    char *skip=stage ? stage[2] : NULL;if(skip)skip[0]=0;
    unsigned oi=0,ci=0,bi=0;
    while (!e && (oi<on || ci<cn || bi<r->member_count)) {
        const char *name=oi<on ? o[oi].path : ci<cn ? c[ci].path : r->members[bi].path;
        if (ci<cn && strcmp(c[ci].path,name)<0)name=c[ci].path;
        if (bi<r->member_count && strcmp(r->members[bi].path,name)<0)name=r->members[bi].path;
        const struct bc_member *ov=member_find(o,on,name),*cv=member_find(c,cn,name),*base=member_find(r->members,r->member_count,name);
        size_t skipn=strlen(skip);
        if (skipn && !strncmp(name,skip,skipn) && name[skipn]=='/') goto member_done;
        skip[0]=0;
        if (ov && cv && ov->type==FM_DIR && cv->type==FM_DIR) { e=stage_dir(b,stage[0],name);if(!e)e=stage_dir(b,stage[1],name);goto member_done; }
        int ou=side_same(ov,base,0),cu=side_same(cv,base,1);
        const struct bc_member *both=NULL;const char *from=NULL;
        if (member_same(ov,cv)) { both=ov;from=r->original; }
        else if (ou && cu) {
            /* Replicas that differ by design keep their own bytes. */
            if (ov) e=stage_put(b,r->original,name,&ov->stamp,stage[0]);
            if (!e && cv) e=stage_put(b,copy,name,&cv->stamp,stage[1]);
            goto member_done;
        } else if (ou || cu) {
            const struct bc_member *changed=ou ? cv : ov,*other=ou ? ov : cv;
            const char *changed_root=ou ? copy : r->original,*other_root=ou ? r->original : copy;
            int changed_side=ou ? 1 : 0;
            if (changed && other && changed->type==FM_FILE && other->type==FM_FILE && b->propagate) {
                char (*paths)[FM_PATH]=malloc(3*sizeof(*paths));if(!paths){e=-ENOMEM;break;}
                struct bc_stamp result;
                e=relative_join(paths[0],changed_root,name);if(!e)e=relative_join(paths[1],other_root,name);
                if(!e)e=relative_join(paths[2],stage[1-changed_side],name);
                char document[FM_PATH];if(!e)e=relative_join(document,r->original,name);
                if(!e)e=propagate_file(b,document,paths[0],paths[1],&changed->stamp,&other->stamp,&result,paths[2]);
                free(paths);
                if(e==-ENOSYS)e=0;   /* no hook: the bit copy below */
                else { if(!e)e=stage_put(b,changed_root,name,&changed->stamp,stage[changed_side]);goto member_done; }
            }
            both=changed;from=changed_root;
        } else if (choice==BC_USE_ORIGINAL) { both=ov;from=r->original; }
        else if (choice==BC_USE_COPY) { both=cv;from=copy; }
        else if (ov && cv && ov->type==FM_FILE && cv->type==FM_FILE && b->reconcile) {
            char (*paths)[FM_PATH]=malloc(4*sizeof(*paths));if(!paths){e=-ENOMEM;break;}
            e=relative_join(paths[0],r->original,name);if(!e)e=relative_join(paths[1],copy,name);
            if(!e)e=relative_join(paths[2],stage[0],name);
            if(!e)e=reconcile_file(b,paths[0],paths[1],paths[2],&ov->stamp,&cv->stamp);
            struct bc_stamp merged;
            if(!e)e=stamp(b,paths[2],&merged);
            if(!e)e=relative_join(paths[3],stage[1],name);
            if(!e)e=copy_file(b,paths[2],paths[3],&merged,NULL,0);
            free(paths);
            if(e==-ENOSYS)e=-EEXIST;
            goto member_done;
        } else { e=-EEXIST;break; }
        if (both) {
            e=stage_put(b,from,name,&both->stamp,stage[0]);
            if (!e) e=stage_put(b,from,name,&both->stamp,stage[1]);
            if (both->type==FM_DIR) strcpy(skip,name);
        } else strcpy(skip,name);   /* deleted on the changed side */
member_done:
        if(oi<on && !strcmp(o[oi].path,name))oi++;
        if(ci<cn && !strcmp(c[ci].path,name))ci++;
        if(bi<r->member_count && !strcmp(r->members[bi].path,name))bi++;
    }
    struct bc_stamp final_o,final_c,now;
    if (!e)e=stamp(b,stage[0],&final_o);
    if (!e)e=stamp(b,stage[1],&final_c);
    if (!e)e=snapshot(b,stage[0],&mo,&mon);
    if (!e)e=snapshot(b,stage[1],&mc,&mcn);
    if (!e && mon!=mcn) e=-EIO;
    for (unsigned i=0;!e && i<mon;i++) {
        if (strcmp(mo[i].path,mc[i].path) || mo[i].type!=mc[i].type) { e=-EIO;break; }
        mo[i].copy_stamp=mc[i].stamp;
    }
    if (!e) { e=stamp(b,r->original,&now);if(!e && !same(&now,original_stamp))e=-EAGAIN; }
    if (!e) { e=stamp(b,copy,&now);if(!e && !same(&now,copy_stamp))e=-EAGAIN; }
    /* Closed stages are immutable sources across both publications; a failed
     * second publication is retried against the old baselines. */
    if (!e)e=copy_file(b,stage[0],r->original,&final_o,original_stamp,1);
    if (!e)e=copy_file(b,stage[1],copy,&final_c,copy_stamp,1);
    if (!e) {
        struct bc_member *old=r->members;unsigned oldn=r->member_count;struct bc_stamp oldstamp=r->base,oldcopy=r->copy_base;
        r->members=mo;r->member_count=mon;r->base=final_o;r->copy_base=final_c;
        e=catalog_save(b);
        if(e) { r->members=old;r->member_count=oldn;r->base=oldstamp;r->copy_base=oldcopy; }
        else { free(old);mo=NULL;r->status=BC_CURRENT; }
    }
    for (unsigned k=0;k<2;k++) if (staged[k]) (void)remove_tree(f,stage[k],0);
    free(stage);free(mo);free(mc);free(o);free(c);return e;
}
int bc_add(struct briefcase *b,const char *original)
{
    if (!b->entries || !safe(original) || fm_beneath(original,b->folder)) return -EINVAL;
    if (b->count==BC_FILES) return -E2BIG;
    const char *name=fm_basename(original);
    if (fm_valid_name(name) || name[0]=='.') return -EINVAL;
    for (unsigned i=0;i<b->count;i++) if (!strcasecmp(name,b->entries[i].name) || fm_same_path(original,b->entries[i].original)) return -EEXIST;
    char l[FM_PATH]; int e=lock(b,l); if (e) return e;
    struct bc_entry *r=&b->entries[b->count]; memset(r,0,sizeof(*r)); strcpy(r->name,name); strcpy(r->original,original);
    char target[FM_PATH]; e=path_of(b,name,target);
    if (!e) e=stamp(b,original,&r->base);
    struct fm_meta meta;
    if (!e) e=b->fs->stat_path(b->fs->ctx,original,&meta);
    if (!e && meta.type==FM_DIR) { r->tree=1;e=snapshot(b,original,&r->members,&r->member_count); }
    if (!e) e=copy_file(b,original,target,&r->base,NULL,0);
    r->copy_base=r->base; b->notify_error=0;
    /* INotifyReplica (Roles\NotifyReplica): each replica learns of the other.
     * A replica may save converted state (Jet keeps the Design Master at the
     * source and a replica in the Briefcase); each side keeps its baseline. */
    if (!e && b->notify && !r->tree) {
        struct bc_stamp next; int n=notify_file(b,original,original,target,&r->base,&next);
        if (!n) r->base=next; else if (n<0 && n!=-ENOSYS) b->notify_error=n;
        if (n!=-ECANCELED) { n=notify_file(b,original,target,original,&r->copy_base,&next);
            if (!n) r->copy_base=next; else if (n<0 && n!=-ENOSYS && !b->notify_error) b->notify_error=n; }
        if (n==-ECANCELED) e=n;
    } else if (!e && b->notify) {
        int n=notify_members(b,r,target); if (n==-ECANCELED) e=n; else b->notify_error=n;
        if (!e) e=stamp(b,original,&r->base);
        if (!e) e=stamp(b,target,&r->copy_base);
    }
    if (!e) { b->count++; e=catalog_save(b); if (e) b->count--; }
    if (e) { free(r->members);memset(r,0,sizeof(*r)); }
    (void)b->fs->unlink(b->fs->ctx,l); return e;
}
int bc_update(struct briefcase *b,unsigned i,enum bc_choice choice)
{
    if (!b->entries || i>=b->count || (unsigned)choice>BC_USE_COPY) return -EINVAL;
    char l[FM_PATH]; int e=lock(b,l); if (e) return e;
    struct bc_stamp o={0},c={0}; e=pair(b,i,&o,&c); struct bc_entry *r=&b->entries[i];
    char copy[FM_PATH]; if (!e) e=path_of(b,r->name,copy);
    struct fm_meta original_meta,copy_meta;int directories=0,files=0;
    if(!e && !b->fs->stat_path(b->fs->ctx,r->original,&original_meta) && !b->fs->stat_path(b->fs->ctx,copy,&copy_meta)) {
        directories=original_meta.type==FM_DIR && copy_meta.type==FM_DIR;
        files=original_meta.type==FM_FILE && copy_meta.type==FM_FILE;
    }
    if (!e && r->tree && directories) {
        e=merge_directory(b,r,copy,&o,&c,choice);
        (void)b->fs->unlink(b->fs->ctx,l);return e;
    }
    int was_tree=r->tree;
    int from=0,hooked=0;
    struct bc_stamp next_original=o,next_copy=c;
    if(!e && r->status==BC_CONFLICT && choice==BC_AUTOMATIC && !directories && b->reconcile) {
        e=reconcile_file(b,r->original,copy,copy,&o,&c);
        if(e==-ENOSYS)e=-EEXIST;
        if(!e)e=stamp(b,copy,&o);
        if(!e){c=o;next_original=next_copy=o;r->status=BC_CURRENT;}
    }
    if(!e && files && b->propagate && (r->status==BC_FROM_ORIGINAL || r->status==BC_TO_ORIGINAL)) {
        int to_copy=r->status==BC_FROM_ORIGINAL;struct bc_stamp updated;
        int h=propagate_file(b,r->original,to_copy ? r->original : copy,to_copy ? copy : r->original,
                             to_copy ? &o : &c,to_copy ? &c : &o,&updated,NULL);
        if(!h) { hooked=1; if(to_copy) next_copy=updated; else next_original=updated; }
        else if(h!=-ENOSYS) e=h;
    }
    if (!e && !hooked) switch (r->status) {
    case BC_CURRENT: break;
    case BC_FROM_ORIGINAL: from=1; break;
    case BC_TO_ORIGINAL: from=2; break;
    case BC_COPY_MISSING: from=1; break; /* restore, never propagate a deletion */
    case BC_ORIGINAL_MISSING: e=-ENOENT; break;
    case BC_UNAVAILABLE: e=r->error; break;
    case BC_CONFLICT: from=choice==BC_USE_ORIGINAL ? 1 : choice==BC_USE_COPY ? 2 : 0; if (!from) e=-EEXIST; break;
    }
    if (!e && from) e=copy_file(b,from==1 ? r->original : copy,from==1 ? copy : r->original,from==1 ? &o : &c,
                              from==1 ? &c : &o,r->status!=BC_COPY_MISSING);
    if (!e && from) next_original=next_copy=from==2 ? c : o;
    if (!e) {
        struct bc_stamp old=r->base,oldcopy=r->copy_base; r->base=next_original; r->copy_base=next_copy;
        struct bc_member *oldmembers=r->members,*members=NULL;unsigned oldcount=r->member_count,count=0;
        struct fm_meta meta;e=b->fs->stat_path(b->fs->ctx,copy,&meta);
        int next_tree=!e && meta.type==FM_DIR;
        if (!e && next_tree)e=snapshot(b,copy,&members,&count);
        if (!e) { r->tree=next_tree;r->members=members;r->member_count=count; }
        if (!e && next_tree) r->copy_base=r->base;
        if (!e) e=catalog_save(b);
        if (e) { r->base=old;r->copy_base=oldcopy;r->members=oldmembers;r->member_count=oldcount;free(members); }
        else { free(oldmembers);r->status=BC_CURRENT; }
    }
    if(e)r->tree=was_tree;
    (void)b->fs->unlink(b->fs->ctx,l); return e;
}
int bc_split(struct briefcase *b,unsigned i)
{
    if (!b->entries || i>=b->count) return -EINVAL;
    char l[FM_PATH]; int e=lock(b,l); if (e) return e;
    struct bc_entry saved=b->entries[i];
    memmove(b->entries+i,b->entries+i+1,(b->count-i-1)*sizeof(saved)); b->count--;
    e=catalog_save(b);
    if (e) { memmove(b->entries+i+1,b->entries+i,(b->count-i)*sizeof(saved)); b->entries[i]=saved; b->count++; }
    else { free(saved.members);memset(&b->entries[b->count],0,sizeof(saved)); }
    (void)b->fs->unlink(b->fs->ctx,l); return e;
}
int bc_catalog_changed(struct briefcase *b)
{
    if (!b->entries) return -EINVAL;
    int e=catalog_read(b,1);
    return e==-EAGAIN ? 1 : e;
}
int bc_member_states(struct briefcase *b,unsigned index,struct bc_member_state **out,unsigned *count)
{
    *out=NULL;*count=0;
    if (!b->entries || index>=b->count) return -EINVAL;
    struct bc_entry *r=&b->entries[index];
    if (!r->tree) return 0;
    char copy[FM_PATH];int e=path_of(b,r->name,copy);if(e)return e;
    struct bc_member *o=NULL,*c=NULL;unsigned on=0,cn=0;
    int oe=snapshot(b,r->original,&o,&on),ce=snapshot(b,copy,&c,&cn);
    if (oe==-ECANCELED || ce==-ECANCELED) { free(o);free(c);return -ECANCELED; }
    unsigned cap=on+cn+r->member_count;
    struct bc_member_state *v=cap ? calloc(cap,sizeof(*v)) : NULL;
    if (cap && !v) { free(o);free(c);return -ENOMEM; }
    unsigned oi=0,ci=0,bi=0,n=0;
    while (oi<on || ci<cn || bi<r->member_count) {
        const char *name=oi<on ? o[oi].path : ci<cn ? c[ci].path : r->members[bi].path;
        if (ci<cn && strcmp(c[ci].path,name)<0)name=c[ci].path;
        if (bi<r->member_count && strcmp(r->members[bi].path,name)<0)name=r->members[bi].path;
        const struct bc_member *ov=oe ? NULL : member_find(o,on,name),*cv=ce ? NULL : member_find(c,cn,name),*base=member_find(r->members,r->member_count,name);
        struct bc_member_state *s=&v[n++];strcpy(s->path,name);
        s->type=ov ? ov->type : cv ? cv->type : base->type;
        if (oe==-ENOENT) s->status=BC_ORIGINAL_MISSING;
        else if (oe || (ce && ce!=-ENOENT)) s->status=BC_UNAVAILABLE;
        else if (ce==-ENOENT) s->status=BC_COPY_MISSING;
        else if (s->type==FM_DIR && ov && cv) s->status=BC_CURRENT;
        else if (member_same(ov,cv)) s->status=BC_CURRENT;
        else if (side_same(ov,base,0) && side_same(cv,base,1)) s->status=BC_CURRENT;
        else if (side_same(ov,base,0)) s->status=BC_TO_ORIGINAL;
        else if (side_same(cv,base,1)) s->status=BC_FROM_ORIGINAL;
        else s->status=BC_CONFLICT;
        if(oi<on && !strcmp(o[oi].path,name))oi++;
        if(ci<cn && !strcmp(c[ci].path,name))ci++;
        if(bi<r->member_count && !strcmp(r->members[bi].path,name))bi++;
    }
    free(o);free(c);*out=v;*count=n;return 0;
}
const char *bc_status_name(enum bc_status status)
{
    static const char *const names[]={N_("Up-to-date"),N_("Update Briefcase copy"),N_("Update original"),N_("Conflict: both changed"),N_("Original unavailable"),N_("Copy missing"),N_("Cannot read files")};
    return (unsigned)status<sizeof(names)/sizeof(*names) ? _(names[status]) : _("Unknown");
}
