/* Maintenance-only ACCOUNT/OWNER roots for the physical layout executor.
 * No live service, policy binding, fresh-store creation or public setter.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "owner_internal.h"
#include "native_plan.h"
#include "native_executor.h"
#include "native_layout_names.h"
#include "../../../apps/accounts/account_rules.h"
#include "vfs.h"
#pragma weak native_layout_views

#define ACCOUNT_BYTES (96u+18u*256u)
struct layout_roots {
    struct vfs_table *table;
    const char *security;
    struct owner_store store;
    uint8_t account[ACCOUNT_BYTES];
    unsigned accounts;
};
static int physical_path(struct layout_roots *w,const char *base,const char *name,char out[FS_PATH_BYTES])
{
    size_t a=strlen(base),b=strlen(name);
    if(a+b+4>FS_PATH_BYTES) return -ENAMETOOLONG;
    out[0]=(char)('A'+w->table->drive); out[1]=':'; memcpy(out+2,base,a);
    out[2+a]='/'; memcpy(out+3+a,name,b+1); return 0;
}
static int read_file(struct layout_roots *w,const char *base,const char *name,void *p,size_t cap,size_t *bytes)
{
    char path[FS_PATH_BYTES]; int e=physical_path(w,base,name,path); if(e) return e;
    int fd=vfs_open(w->table,path,VFS_READ,VFS_DENY_ALL,0); if(fd<0) return fd;
    struct fat_entry entry; e=vfs_handle_stat(w->table,fd,&entry,0);
    if(!e && ((entry.attr&FAT_ATTR_DIR) || entry.size>cap)) e=-EIO;
    size_t used=0;
    while(!e && used<entry.size) {
        size_t n=0; e=vfs_read(w->table,fd,(uint8_t *)p+used,entry.size-used,&n);
        if(!e && !n) e=-EIO;
        used+=n;
    }
    int closed=vfs_close(w->table,fd); if(!e) e=closed;
    if(!e) *bytes=used;
    return e;
}
static const char *const files[]={"Owner/store.0","Owner/store.1","Owner/commit.0","Owner/commit.1","Owner/checkpoint"};
static int roots_read(void *ctx,unsigned file,void *p,size_t cap,size_t *bytes)
{
    struct layout_roots *w=ctx;
    return file<5?read_file(w,w->security,files[file],p,cap,bytes):-EINVAL;
}
static int roots_write(void *ctx,unsigned file,const void *p,size_t bytes)
{
    struct layout_roots *w=ctx; if(file>=5) return -EINVAL;
    char path[FS_PATH_BYTES]; int e=physical_path(w,w->security,files[file],path); if(e) return e;
    int fd=vfs_open(w->table,path,VFS_WRITE|VFS_CREATE|VFS_TRUNCATE,VFS_DENY_ALL,FAT_ATTR_HIDDEN|FAT_ATTR_SYSTEM);
    if(fd<0) return fd;
    size_t n=0; e=vfs_write(w->table,fd,p,bytes,&n); if(!e && n!=bytes) e=-EIO;
    int closed=vfs_close(w->table,fd); return e?e:closed;
}
static int roots_flush(void *ctx,unsigned file)
{
    struct layout_roots *w=ctx; if(file>=5) return -EINVAL;
    char path[FS_PATH_BYTES]; int e=physical_path(w,w->security,files[file],path); if(e) return e;
    int fd=vfs_open(w->table,path,VFS_READ,VFS_DENY_ALL,0); if(fd<0) return fd;
    e=vfs_commit(w->table,fd); int closed=vfs_close(w->table,fd); return e?e:closed;
}
static int roots_barrier(void *ctx)
{ struct layout_roots *w=ctx; return vfs_flush_drive(w->table,w->table->drive); }
static int physical_stat(struct layout_roots *w,const char *root,struct fat_entry *entry)
{
    char path[FS_PATH_BYTES]; size_t n=strlen(root);
    if(n+3>sizeof(path)) return -ENAMETOOLONG;
    path[0]=(char)('A'+w->table->drive); path[1]=':'; memcpy(path+2,root,n+1);
    return vfs_stat(w->table,path,entry);
}
static int directory_proof(struct layout_roots *w,const char *root,uint8_t proof[32])
{
    struct fat_entry entry; int e=physical_stat(w,root,&entry); if(e) return e;
    if(!(entry.attr&FAT_ATTR_DIR) || !entry.first) return -ENOTDIR;
    owner_object_proof(w->table->vfs->volumes[w->table->drive],&entry,proof); return 0;
}
static int no_pending_account(struct layout_roots *w)
{
    static const char *const pending[]={"accounts.db.txn","accounts.db.new","accounts.db.bak",
        "accounts.local","accounts.local.new","accounts.local.bak","owner.checkpoint.pending",
        "owner.checkpoint.pending.new","owner.checkpoint.pending.bak"};
    for(unsigned i=0;i<sizeof(pending)/sizeof(*pending);i++) {
        char path[FS_PATH_BYTES]; int e=physical_path(w,w->security,pending[i],path); if(e) return e;
        struct fat_entry entry; e=vfs_stat(w->table,path,&entry);
        if(!e) return -EBUSY;
        if(e!=-ENOENT) return e;
    }
    return 0;
}
static bool login_valid(const uint8_t *p)
{
    return opadded(p,32) && acct_rule_name_stored((const char *)p);
}
static bool login_same(const uint8_t *p,const char *name)
{
    return acct_rule_name_equal((const char *)p,name);
}
static bool picture_valid(const uint8_t *p)
{
    if(!opadded(p,96)) return false;
    if(!*p) return true;
    unsigned component=0;
    for(unsigned i=0;p[i];i++) {
        unsigned c=p[i];
        if(c=='/') { if(!component) return false; component=0; }
        else {
            if(!((c>='a' && c<='z') || (c>='A' && c<='Z') || (c>='0' && c<='9') || c=='_' || c=='-' || c=='.')) return false;
            if(c=='.' && (!component || p[i-1]=='.')) return false;
            component++;
        }
    }
    return component!=0;
}
/* CIUKISEC v2's published (non-seed) rules, matching acct_validate. Invalid
 * private records require ACCOUNT recovery before any physical migration. */
static int account_records(const uint8_t *p,unsigned count)
{
    uint32_t next=fs_rd32(p+24),flags=fs_rd32(p+32),origin=fs_rd32(p+52),automatic=fs_rd32(p+56);
    if(next<1000 || (flags&~7u) || origin<1 || origin>3 || (!!(flags&2)!=(next==UINT32_MAX)) ||
       (!!(flags&1)!=(origin==3)) || (automatic && (automatic!=1000 || origin!=1))) return -EIO;
    unsigned enabled=0; bool ready=false,admin=false;
    for(unsigned i=0;i<count;i++) {
        const uint8_t *r=p+96+256*i;
        uint32_t uid=fs_rd32(r),f=fs_rd32(r+4),group=fs_rd32(r+8),old=fs_rd32(r+20);
        if((i && fs_rd32(r-256)>=uid) || (f&~31u) || !login_valid(r+24) || !picture_valid(r+104) || !ozero(r+200,56)) return -EIO;
        if(i<2) {
            if(uid!=(i?501u:500u) || !osame((const char *)r+24,i?"Guest":"CiukiAdministrator") ||
               group!=(i?4u:3u) || !(f&2)) return -EIO;
        } else {
            static const char *const reserved[]={"SYSTEM","CiukiAdministrator","CiukiUser","Guest","Administrators","Users","Guests"};
            if(uid<1000 || uid>=next || (f&2) || (group!=2 && group!=3)) return -EIO;
            for(unsigned j=0;j<sizeof(reserved)/sizeof(*reserved);j++)
                if(login_same(r+24,reserved[j]) && !(origin==1 && uid==1000 && osame((const char *)r+24,"CiukiUser"))) return -EIO;
        }
        if(old && (origin!=3 || uid<1000)) return -EIO;
        if((f&16) && (!old || (f&1) || !(f&4))) return -EIO;
        for(unsigned j=0;j<i;j++) {
            const uint8_t *prior=p+96+256*j;
            if(login_same(r+24,(const char *)prior+24) || (old && old==fs_rd32(prior+20))) return -EIO;
        }
        enabled+=(f&1)!=0;
        if(f&8) {
            if(uid!=1000 || origin!=1 || !osame((const char *)r+24,"CiukiUser") || group!=3 ||
               (f&16) || old || !(f&1) || automatic!=1000 || (flags&4)) return -EIO;
            ready=true;
        }
        if(f&4) { if(fs_rd32(r+12)!=1 || fs_rd32(r+16)!=10000) return -EIO; }
        else if(fs_rd32(r+12) || fs_rd32(r+16) || !ozero(r+56,48) || (f&1)) return -EIO;
        if((f&8) && !(f&4)) return -EIO;
        admin|=group==3 && (f&1) && !(f&16) && (f&4);
    }
    return !admin || (ready && enabled!=1) || (automatic && !ready) || ((flags&4) && automatic)?-EIO:0;
}
static int account_read(struct layout_roots *w)
{
    size_t n=0; uint8_t *p=w->account; int e=read_file(w,w->security,"accounts.db",p,sizeof(w->account),&n);
    if(e) return e==-ENOENT?-EIO:e;
    unsigned count=fs_rd32(p+28);
    if(n<96 || memcmp(p,"CIUKISEC",8) || fs_rd32(p+8)!=2 || fs_rd32(p+12)!=96 ||
       !ow64(p+16) || count<2 || count>18 || fs_rd32(p+36)!=256 || n!=96+256*count ||
       memcmp(p+40,w->store.sid,12) || fs_rd32(p+60)) return -EIO;
    uint8_t saved[32],sum[32]; memcpy(saved,p+64,32); memset(p+64,0,32); sha256(p,n,sum); memcpy(p+64,saved,32);
    if(memcmp(sum,saved,32)) return -EIO;
    sha256(p,n,sum);
    if(ow64(p+16)<w->store.committed_accounts_high ||
       (ow64(p+16)==w->store.committed_accounts_high && memcmp(sum,w->store.committed_accounts_digest,32))) return -EIO;
    e=account_records(p,count); if(e) return e;
    w->accounts=count; return 0;
}
static int roots_open(struct layout_roots *w,struct vfs_table *t,bool native)
{
    if(!t || !t->vfs || t->drive>=26 || !t->vfs->volumes[t->drive]) return -EINVAL;
    /* This is an early-mount maintenance interface, never a live setter. */
    if(t->subject || t->vfs->policy[t->drive] ||
       (native_layout_views && native_layout_views(t->vfs,t->drive))) return -EBUSY;
    struct fat_volume *v=t->vfs->volumes[t->drive];
    if(v->start>UINT32_MAX || !v->volume_serial) return -EIO;
    w->table=t; w->security=native?"/CiukiOS/System/Security":"/System/Security";
    w->store.volume=(v->start<<32)|v->volume_serial;
    w->store.io=(struct owner_backend){.ctx=w,.read=roots_read,.write=roots_write,.flush=roots_flush,.barrier=roots_barrier};
    /* No store is the unprovisioned sentinel; an incomplete store is EIO. */
    bool present=false;
    for(unsigned i=0;i<4;i++) {
        char path[FS_PATH_BYTES]; int e=physical_path(w,w->security,files[i],path); if(e) return e;
        struct fat_entry entry; e=vfs_stat(t,path,&entry);
        if(!e) present=true; else if(e!=-ENOENT && e!=-FS_ENOTDIR) return e;
    }
    if(!present) {
        char path[FS_PATH_BYTES]; int e=physical_path(w,w->security,"accounts.db",path); if(e) return e;
        struct fat_entry entry; e=vfs_stat(t,path,&entry);
        return !e?-EIO:e==-ENOENT || e==-FS_ENOTDIR?-ENOENT:e;
    }
    uint8_t sid[64],sum[32]; size_t n=0; int e=read_file(w,w->security,"machine.sid",sid,sizeof(sid),&n);
    if(e) return e==-ENOENT?-EIO:e;
    if(n!=64) return -EIO;
    sha256(sid,32,sum);
    if(memcmp(sid,"CIUKISID",8) || fs_rd32(sid+20) || ow64(sid+24)!=w->store.volume ||
       ozero(sid+8,12) || memcmp(sum,sid+32,32)) return -EIO;
    for(unsigned i=0;i<3;i++) w->store.sid[i]=fs_rd32(sid+8+4*i);
    /* Read both root syntaxes while no generation has namespace admission. */
    e=owner_load_layout(&w->store,false,1); if(e) return e;
    w->store.ready=true;
    if(w->store.active || w->store.root_key || w->store.candidate) return -EBUSY;
    for(unsigned i=0;i<w->store.profile_count+w->store.root_count;i++) {
        const struct owner_record *r=i<w->store.profile_count?&w->store.profiles[i]:&w->store.roots[i-w->store.profile_count];
        if(r->pending || ozero(r->proof,32)) return -EIO;
    }
    e=no_pending_account(w); if(!e) e=account_read(w); return e;
}
static const uint8_t *account_uid(const struct layout_roots *w,uint32_t uid)
{
    for(unsigned i=0;i<w->accounts;i++) {
        const uint8_t *r=w->account+96+256*i; if(fs_rd32(r)==uid) return r;
    }
    return NULL;
}
static int account_set(const struct layout_roots *w)
{
    for(unsigned i=0;i<w->accounts;i++) {
        uint32_t uid=fs_rd32(w->account+96+256*i); unsigned found=0;
        for(unsigned j=0;j<w->store.profile_count;j++)
            if(w->store.profiles[j].binding.uid==uid && !w->store.profiles[j].retired) found++;
        if(found!=1) return -EIO;
    }
    for(unsigned i=0;i<w->store.profile_count;i++)
        if(!!account_uid(w,w->store.profiles[i].binding.uid)==w->store.profiles[i].retired) return -EIO;
    return 0;
}
static void suffix(char *p,uint32_t uid)
{
    const char hex[]="0123456789abcdef"; *p++='-';
    for(unsigned i=0;i<8;i++) *p++=hex[(uid>>(28-4*i))&15];
    *p=0;
}
static int candidate(struct layout_roots *w,const struct nl_plan_account *rows,unsigned count,const char *path)
{
    for(unsigned i=0;i<count;i++) if(nl_name_fold_equal(rows[i].new_root,path)) return 1;
    struct fat_entry entry; int e=physical_stat(w,path,&entry);
    return !e?1:e==-ENOENT || e==-FS_ENOTDIR?0:e;
}
int native_layout_generations(struct vfs_table *t,uint64_t *accounts,uint64_t *owners)
{
    if(!accounts || !owners) return -EINVAL;
    *accounts=*owners=0;
    struct layout_roots *w=oalloc(sizeof(*w)); if(!w) return -ENOMEM;
    int e=roots_open(w,t,false);
    if(e==-ENOENT) e=roots_open(w,t,true);
    if(!e) e=account_set(w);
    if(!e) { *accounts=ow64(w->account+16); *owners=w->store.generation; }
    owner_close(&w->store); ofree(w,sizeof(*w)); return e;
}
int native_layout_accounts(struct vfs_table *t,struct nl_plan_account *rows,unsigned capacity,unsigned *count)
{
    if(!count || (capacity && !rows)) return -EINVAL;
    *count=0; struct layout_roots *w=oalloc(sizeof(*w)); if(!w) return -ENOMEM;
    int e=roots_open(w,t,false); if(!e) e=account_set(w);
    unsigned total=w->store.profile_count;
    if(!e && capacity<total) e=-ENOSPC;
    for(unsigned i=0;!e && i<total;i++) {
        const struct owner_record *r=NULL;
        for(unsigned j=0;j<total;j++) {
            const struct owner_record *p=&w->store.profiles[j];
            if((!i || p->binding.uid>rows[i-1].uid) && (!r || p->binding.uid<r->binding.uid)) r=p;
        }
        if(!r || !owner_profile_path(r->binding.path)) { e=-EIO; break; }
        uint8_t proof[32]; e=directory_proof(w,r->binding.path,proof);
        if(!e && memcmp(proof,r->proof,32)) e=-EIO;
        if(e) break;
        struct nl_plan_account *out=&rows[i]; memset(out,0,sizeof(*out));
        out->uid=r->binding.uid; memcpy(out->old_root,r->binding.path,64);
        const uint8_t *a=account_uid(w,out->uid);
        const char *leaf=r->binding.path;
        for(const char *p=leaf;*p;p++) if(*p=='/') leaf=p+1;
        const char *login=a?(const char *)a+24:leaf;
        size_t length=strlen(login); static const char base[]="/CiukiOS/Users/";
        if(length>31) { e=-EINVAL; break; }
        memcpy(out->new_root,base,sizeof(base)-1); memcpy(out->new_root+sizeof(base)-1,login,length+1);
        bool spelled=false; int occupied=1;
        for(unsigned fallback=0;fallback<3 && occupied>0;fallback++) {
            if(fallback==2 && spelled) break; /* occupied valid suffix: never choose another root */
            if(fallback==1) suffix(out->new_root+sizeof(base)-1+length,out->uid);
            else if(fallback==2) {
                /* Match acct_profile_root: a login with non-ASCII bytes
                 * cannot use even the suffixed spelling. Keep the login in
                 * ACCOUNT and bind its profile to u<eight-hex-uid>. */
                memset(out->new_root,0,sizeof(out->new_root)); memcpy(out->new_root,base,sizeof(base)-1);
                suffix(out->new_root+sizeof(base)-1,out->uid); out->new_root[sizeof(base)-1]='u';
            }
            bool valid=nl_name_native_root(out->new_root);
            if(fallback==1) spelled=valid;
            occupied=!valid || (!fallback && r->retired)?1:candidate(w,rows,i,out->new_root);
        }
        if(occupied) e=occupied<0?occupied:-EEXIST;
    }
    if(!e) *count=total;
    else if(rows && capacity) memset(rows,0,(capacity<total?capacity:total)*sizeof(*rows));
    owner_close(&w->store); ofree(w,sizeof(*w)); return e;
}
int native_layout_rebind(struct vfs_table *t,const struct nl_plan_account *rows,unsigned count,bool inverse)
{
    if(count>OWNER_PROFILES || (count && !rows)) return -EINVAL;
    for(unsigned i=0;i<count;i++) {
        if((i && rows[i-1].uid>=rows[i].uid) || !owner_profile_path(rows[i].old_root) ||
           !nl_name_native_root(rows[i].new_root)) return -EINVAL;
        for(unsigned j=0;j<i;j++) if(nl_name_fold_equal(rows[i].old_root,rows[j].old_root) ||
            nl_name_fold_equal(rows[i].new_root,rows[j].new_root)) return -EINVAL;
    }
    struct layout_roots *w=oalloc(sizeof(*w)); if(!w) return -ENOMEM;
    int e=roots_open(w,t,!inverse);
    if(e==-ENOENT && !count) e=0;
    if(!e && w->store.profile_count!=count) e=-EIO;
    if(!e && count) e=account_set(w);
    bool changed=false;
    /* Validate the ENTIRE set first. The authenticated executor can split a
     * profile into a newly created root (nested suffixes move separately),
     * so a changed root gets its new proof under that maintenance authority.
     * A record already at its destination must retain its exact proof. */
    for(unsigned i=0;!e && i<count;i++) {
        struct owner_record *r=NULL;
        for(unsigned j=0;j<count;j++) if(w->store.profiles[j].binding.uid==rows[i].uid) r=&w->store.profiles[j];
        const char *from=inverse?rows[i].new_root:rows[i].old_root,*to=inverse?rows[i].old_root:rows[i].new_root;
        if(!r || (memcmp(r->binding.path,from,64) && memcmp(r->binding.path,to,64))) { e=-EIO; break; }
        uint8_t proof[32]; e=directory_proof(w,to,proof);
        bool already=!memcmp(r->binding.path,to,64);
        if(!e && already && memcmp(proof,r->proof,32)) e=-EIO;
        if(!e) {
            struct fat_entry entry; int source=physical_stat(w,from,&entry);
            if(!source) e=-EEXIST;
            else if(source!=-ENOENT && source!=-FS_ENOTDIR) e=source;
        }
        if(!e) changed|=memcmp(r->binding.path,to,64)!=0;
    }
    /* Creator-root records are not relocated by this plan. */
    for(unsigned i=0;!e && i<w->store.root_count;i++) {
        struct owner_record *r=&w->store.roots[i]; struct fat_entry entry;
        e=physical_stat(w,r->binding.path,&entry);
        if(e==-ENOENT && r->retired) { e=0; continue; }
        if(!e) { uint8_t proof[32]; owner_object_proof(t->vfs->volumes[t->drive],&entry,proof); if(memcmp(proof,r->proof,32)) e=-EIO; }
    }
    if(!e && changed && w->store.generation_high==UINT64_MAX) e=-EOVERFLOW;
    if(!e && changed) {
        uint64_t generation=++w->store.generation_high;
        for(unsigned i=0;!e && i<count;i++) for(unsigned j=0;j<count;j++) {
            struct owner_record *r=&w->store.profiles[j]; if(r->binding.uid!=rows[i].uid) continue;
            const char *to=inverse?rows[i].old_root:rows[i].new_root;
            memcpy(r->binding.path,to,64); r->binding.generation=generation;
            /* Recompute after validation, before the single publication. */
            e=directory_proof(w,to,r->proof); if(e) break;
        }
        if(!e) { w->store.generation=generation; e=owner_persist(&w->store); }
    }
    owner_close(&w->store); ofree(w,sizeof(*w)); return e;
}
