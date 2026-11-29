/* Native layout migration executor: the kernel side of the update that moves
 * an installed layout-0 system volume to layout 1 (docs/validation/
 * fx-layout-exec.md). Every relocation is one journalled intent (nl_arm,
 * nl_replay); directories are created with ordinary FAT operations; an
 * emptied source directory is parked, not deleted, so the inverse returns
 * the same object. A volatile indexed traversal advances after each durable
 * step; a cut rebuilds it from the current tree after journal replay.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/abi.h>
#include "fat.h"
#include "vfs.h"
#include "native_layout_fat.h"
#include "native_executor.h"
#include <ciuki/sha256.h>
#ifdef FS_HOST
#include <stdio.h>
#define exec_log(...) do { printf(__VA_ARGS__); putchar('\n'); } while (0)
#else
#include <ciuki/kernel.h>
#define exec_log(...) klog(__VA_ARGS__)
#endif

#define RUN_BYTES (512u+NL_PLAN_ACCOUNTS*132u+NL_PLAN_BUNDLED*64u)
#define MARKER_MAX 65536u
#define WANT_ACCOUNTS 1
#define WANT_REBIND 2
#define WANT_UNBIND 3
static const char *const journal_names[8]={"SELECT.0","SELECT.1","CHECK.0","CHECK.1","INTENT.0","INTENT.1","LOG0","LOG1"};

struct run {
    uint64_t volume, accounts_generation, owners_generation;
    uint8_t update[32], plan[32], marker[32];
    uint32_t moves, account_count, bundled_count, generations;
    struct nl_plan_account accounts[NL_PLAN_ACCOUNTS];
    char bundled[NL_PLAN_BUNDLED][64];
};
struct exec {
    struct vfs *vfs; unsigned drive; struct fat_volume *v; uint64_t volume;
    struct nl_fat adapter; struct nl_journal j; struct nl_io io; bool bound;
    struct run run; bool have_run, have_accounts, rebound, unbound, force_undo, generations_known;
    uint64_t accounts_generation, owners_generation;
    struct nl_plan plan; struct nl_plan_op op;
    struct fat_entry a, b, c;
    uint8_t identity[32], run_digest[32];
    unsigned result, blocker; bool user_rollback;
    char where[NL_PLAN_PATH], scratch[NL_PLAN_PATH];
    char grow[244]; /* a full-length placeholder name: 20 long-name slots and one short */
    uint8_t *intent, *file; /* 64 KiB each */
    struct tree_index *index;
    struct nl_plan_cursor *cursor;
    bool forward_complete;
    const char *phase;
    unsigned progress;
    int generations_error;
};

static void progress(struct exec *x,const char *phase,unsigned done,unsigned total)
{
    unsigned percent=total ? (unsigned)((uint64_t)done*100/total) : 0;
    if(percent>100) percent=100;
    bool changed=!x->phase || strncmp(x->phase,phase,32);
    if(changed) { x->phase=phase; x->progress=0; }
    else if(percent/5<=x->progress/5) return;
#ifndef FS_HOST
    /* Migration must be visible even when ordinary boot logs are quiet. */
    if(changed) console_wake();
#endif
    unsigned first=changed ? 0 : (x->progress/5+1)*5;
    for(unsigned p=first;p<=percent;p+=5)
        exec_log("[layout] %s: items %u/%u (%u%%) - milestone %u%% - Do not switch off.",phase,done,total,percent,p);
    x->progress=percent;
}

/* ---- records ----------------------------------------------------------- */
static uint32_t crc(const uint8_t *p,size_t n)
{
    uint32_t x=UINT32_MAX;
    for(size_t i=0;i<n;i++) { x^=i>=48 && i<52 ? 0 : p[i]; for(unsigned b=0;b<8;b++) x=(x>>1)^(0xedb88320u&(0u-(x&1))); }
    return ~x;
}
static void envelope(uint8_t *p,const char *magic,uint32_t bytes)
{ memcpy(p,magic,4); fs_wr16(p+4,1); fs_wr16(p+6,64); fs_wr32(p+8,bytes); fs_wr32(p+48,crc(p,bytes)); }
static bool enveloped(const uint8_t *p,const char *magic,uint32_t bytes)
{ return !memcmp(p,magic,4) && fs_rd16(p+4)==1 && fs_rd16(p+6)==64 && fs_rd32(p+8)==bytes && fs_rd32(p+48)==crc(p,bytes); }
void nl_exec_request_encode(const struct nl_exec_request *r,uint8_t out[512])
{
    memset(out,0,512); fs_wr32(out+64,r->action); fs_wr32(out+68,r->generations ? 1u : 0u);
    nl_put64(out+72,r->volume); nl_put64(out+80,r->accounts); nl_put64(out+88,r->owners);
    memcpy(out+96,r->update,32); envelope(out,"CMRQ",512);
}
int nl_exec_request_decode(const uint8_t in[512],struct nl_exec_request *r)
{
    if(!enveloped(in,"CMRQ",512) || fs_rd32(in+64)<NL_EXEC_MIGRATE || fs_rd32(in+64)>NL_EXEC_FINALIZE || fs_rd32(in+68)>1) return -FS_EUCLEAN;
    r->action=fs_rd32(in+64); r->generations=fs_rd32(in+68)!=0;
    r->volume=nl_get64(in+72); r->accounts=nl_get64(in+80); r->owners=nl_get64(in+88); memcpy(r->update,in+96,32);
    return 0;
}
static size_t run_encode(const struct run *r,uint8_t *p)
{
    size_t bytes=512u+r->account_count*132u+r->bundled_count*64u; memset(p,0,bytes);
    nl_put64(p+64,r->volume); nl_put64(p+72,r->accounts_generation); nl_put64(p+80,r->owners_generation);
    memcpy(p+88,r->update,32); memcpy(p+120,r->plan,32); memcpy(p+152,r->marker,32);
    fs_wr32(p+184,r->moves); fs_wr32(p+188,r->account_count); fs_wr32(p+192,r->bundled_count); fs_wr32(p+196,r->generations);
    uint8_t *at=p+512;
    for(unsigned i=0;i<r->account_count;i++,at+=132) { fs_wr32(at,r->accounts[i].uid); memcpy(at+4,r->accounts[i].old_root,64); memcpy(at+68,r->accounts[i].new_root,64); }
    for(unsigned i=0;i<r->bundled_count;i++,at+=64) memcpy(at,r->bundled[i],64);
    envelope(p,"CMRN",(uint32_t)bytes); return bytes;
}
static int run_decode(const uint8_t *p,size_t n,struct run *r)
{
    if(n<512 || n>RUN_BYTES || !enveloped(p,"CMRN",(uint32_t)n)) return -FS_EUCLEAN;
    memset(r,0,sizeof(*r));
    r->volume=nl_get64(p+64); r->accounts_generation=nl_get64(p+72); r->owners_generation=nl_get64(p+80);
    memcpy(r->update,p+88,32); memcpy(r->plan,p+120,32); memcpy(r->marker,p+152,32);
    r->moves=fs_rd32(p+184); r->account_count=fs_rd32(p+188); r->bundled_count=fs_rd32(p+192); r->generations=fs_rd32(p+196);
    if(r->account_count>NL_PLAN_ACCOUNTS || r->bundled_count>NL_PLAN_BUNDLED ||
       n!=512u+r->account_count*132u+r->bundled_count*64u) return -FS_EUCLEAN;
    const uint8_t *at=p+512;
    for(unsigned i=0;i<r->account_count;i++,at+=132) {
        r->accounts[i].uid=fs_rd32(at); memcpy(r->accounts[i].old_root,at+4,64); memcpy(r->accounts[i].new_root,at+68,64);
        if(at[4]!='/' || at[67] || at[68]!='/' || at[131]) return -FS_EUCLEAN;
    }
    for(unsigned i=0;i<r->bundled_count;i++,at+=64) { memcpy(r->bundled[i],at,64); if(at[0]!='/' || at[63]) return -FS_EUCLEAN; }
    return 0;
}

/* ---- the volume by physical path (raw FAT, exclusive reservation) ------- */
static int walk(struct fat_volume *v,const char *path,struct fat_entry *out)
{
    if(!path || path[0]!='/') return -FS_EINVAL;
    memset(out,0,sizeof(*out)); out->first=v->root; out->attr=FAT_ATTR_DIR;
    for(const char *at=path+1;*at;) {
        const char *end=at; while(*end && *end!='/') end++;
        size_t n=(size_t)(end-at); if(!n || n>=FS_NAME_BYTES) return -FS_EINVAL;
        if(!(out->attr&FAT_ATTR_DIR)) return -FS_ENOTDIR;
        char name[FS_NAME_BYTES]; memcpy(name,at,n); name[n]=0;
        int e=fat_lookup(v,out->first,name,out); if(e) return e;
        at=*end ? end+1 : end;
    }
    return 0;
}
static int present(struct fat_volume *v,const char *path,struct fat_entry *scratch)
{ int e=walk(v,path,scratch); return !e ? ((scratch->attr&FAT_ATTR_DIR) ? 2 : 1) : e==-FS_ENOENT || e==-FS_ENOTDIR ? 0 : e; }
/* parent receives the directory part ("/" for a root entry); the leaf follows. */
static const char *split(const char *path,char parent[NL_PLAN_PATH])
{
    size_t n=strlen(path); while(n>1 && path[n-1]!='/') n--;
    size_t d=n>1 ? n-1 : 1; memcpy(parent,path,d); parent[d]=0;
    return path+n;
}
static int make_directories(struct exec *x,const char *path)
{
    struct fat_volume *v=x->v; size_t n=strlen(path); if(n>=NL_PLAN_PATH) return -ENAMETOOLONG;
    char *prefix=fs_alloc(NL_PLAN_PATH),*parent=fs_alloc(NL_PLAN_PATH); int e=prefix && parent ? 0 : -FS_ENOMEM;
    for(size_t i=1;!e && i<=n;i++) {
        if(path[i] && path[i]!='/') continue;
        memcpy(prefix,path,i); prefix[i]=0;
        int k=present(v,prefix,&x->c); if(k<0) e=k; else if(k==1) e=-FS_ENOTDIR;
        if(e || k) continue;
        const char *leaf=split(prefix,parent); e=walk(v,parent,&x->c);
        if(!e) e=fat_create(v,x->c.first,leaf,FAT_ATTR_DIR,&x->c);
    }
    if(prefix) fs_free(prefix);
    if(parent) fs_free(parent);
    return e ? e : fat_commit(v);
}
static int read_file(struct exec *x,const char *path,void *out,size_t cap,size_t *bytes)
{
    int e=walk(x->v,path,&x->c); if(e) return e==-FS_ENOTDIR ? -FS_ENOENT : e;
    if(x->c.attr&FAT_ATTR_DIR) return -FS_EISDIR;
    if(x->c.size>cap) return -FS_EFBIG;
    size_t done=0; e=x->c.size ? fat_read(x->v,&x->c,0,out,x->c.size,&done) : 0;
    if(!e && done!=x->c.size) e=-FS_EIO;
    if(!e) *bytes=done;
    return e;
}
static int remove_file(struct exec *x,const char *path)
{
    int e=walk(x->v,path,&x->c); if(e==-FS_ENOENT || e==-FS_ENOTDIR) return 0;
    if(!e) e=fat_remove(x->v,&x->c,(x->c.attr&FAT_ATTR_DIR)!=0);
    return e ? e : fat_commit(x->v);
}
/* A complete file or none: written beside its name, committed, then renamed. */
static int write_file(struct exec *x,const char *path,const void *data,size_t n)
{
    struct fat_volume *v=x->v; char *parent=fs_alloc(NL_PLAN_PATH); if(!parent) return -FS_ENOMEM;
    const char *leaf=split(path,parent); struct fat_entry *d=&x->b;
    int e=walk(v,parent,d);
    if(!e && !fat_lookup(v,d->first,"MIGRATE.TMP",&x->c)) e=fat_remove(v,&x->c,false);
    if(!e) e=fat_create(v,d->first,"MIGRATE.TMP",0,&x->c);
    size_t done=0;
    if(!e && n) e=fat_write(v,&x->c,0,data,n,&done);
    if(!e && done!=n) e=-FS_EIO;
    if(!e) e=fat_commit(v);
    if(!e) { struct fat_entry *old=&x->a; int k=fat_lookup(v,d->first,leaf,old); if(!k) e=fat_remove(v,old,false); else if(k!=-FS_ENOENT) e=k; }
    if(!e) e=fat_rename(v,&x->c,d->first,leaf);
    fs_free(parent); return e ? e : fat_commit(v);
}
static int rename_file(struct exec *x,const char *from,const char *to)
{
    char *parent=fs_alloc(NL_PLAN_PATH); if(!parent) return -FS_ENOMEM;
    const char *leaf=split(to,parent);
    int e=walk(x->v,parent,&x->b);
    if(!e) e=walk(x->v,from,&x->c);
    if(!e) e=fat_rename(x->v,&x->c,x->b.first,leaf);
    fs_free(parent); return e ? e : fat_commit(x->v);
}
/* First entry of a directory that is not "." or "..": 1, 0 or -errno. */
static int first_child(struct fat_volume *v,uint32_t directory,struct fat_entry *out)
{
    uint32_t cursor=0;
    for(;;) {
        int e=fat_next(v,directory,&cursor,out); if(e) return e==-FS_ENOENT ? 0 : e;
        if(out->attr&FAT_ATTR_VOLUME) continue;
        if(out->name[0]=='.' && (!out->name[1] || (out->name[1]=='.' && !out->name[2]))) continue;
        return 1;
    }
}
static int purge(struct exec *x,const char *path,unsigned depth)
{
    if(depth>8) return -FS_ELOOP;
    struct fat_entry *dir=fs_alloc(sizeof(*dir)),*child=fs_alloc(sizeof(*child)); char *full=fs_alloc(NL_PLAN_PATH);
    int e=dir && child && full ? walk(x->v,path,dir) : -FS_ENOMEM;
    if(e==-FS_ENOENT || e==-FS_ENOTDIR) e=1;
    while(!e) {
        int r=first_child(x->v,dir->first,child); if(r<=0) { e=r; break; }
        if(child->attr&FAT_ATTR_DIR) {
            size_t n=strlen(path),k=strlen(child->name);
            if(n+k+2>NL_PLAN_PATH) { e=-ENAMETOOLONG; break; }
            memcpy(full,path,n); full[n]='/'; memcpy(full+n+1,child->name,k+1);
            e=purge(x,full,depth+1);
        } else e=fat_remove(x->v,child,false);
    }
    if(!e) e=fat_remove(x->v,dir,true);
    if(e==1) e=0;
    if(dir) fs_free(dir);
    if(child) fs_free(child);
    if(full) fs_free(full);
    return e ? e : fat_commit(x->v);
}

/* ---- plan tree over the raw volume ------------------------------------- */
static unsigned fold(unsigned char c) { return c>='A' && c<='Z' ? c+32u : c; }
static int compare(const char *a,const char *b)
{
    for(;;a++,b++) { unsigned p=fold((unsigned char)*a),q=fold((unsigned char)*b); if(p!=q) return p<q ? -1 : 1; if(!p) return 0; }
}
#include "native_executor_index.inc"
static int tree_kind(void *ctx,const char *path)
{
    struct exec *x=ctx; if(x->index) return index_kind(ctx,path);
    struct fat_entry *e=fs_alloc(sizeof(*e)); if(!e) return -FS_ENOMEM;
    int k=present(x->v,path,e); fs_free(e); return k;
}
static int tree_next(void *ctx,const char *directory,const char *after,char name[FS_NAME_BYTES],bool *is_dir)
{
    struct exec *x=ctx; if(x->index) return index_next(ctx,directory,after,name,is_dir);
    struct fat_entry *e=fs_alloc(sizeof(*e)); char *best=fs_alloc(FS_NAME_BYTES);
    int r=e && best ? walk(x->v,directory,e) : -FS_ENOMEM; bool found=false,dir=false;
    if(!r && !(e->attr&FAT_ATTR_DIR)) r=-FS_ENOTDIR;
    uint32_t parent=r ? 0 : e->first,cursor=0;
    while(!r) {
        r=fat_next(x->v,parent,&cursor,e); if(r) { if(r==-FS_ENOENT) r=0; break; }
        if((e->attr&FAT_ATTR_VOLUME) || !compare(e->name,".") || !compare(e->name,"..")) continue;
        if(after && compare(e->name,after)<=0) continue;
        if(found && compare(e->name,best)>=0) continue;
        memcpy(best,e->name,strlen(e->name)+1); found=true; dir=(e->attr&FAT_ATTR_DIR)!=0;
    }
    if(!r && found) { memcpy(name,best,strlen(best)+1); *is_dir=dir; r=1; }
    if(e) fs_free(e);
    if(best) fs_free(best);
    return r;
}
static void plan_bind(struct exec *x)
{
    x->plan=(struct nl_plan){.tree={x,tree_kind,tree_next},.accounts=x->run.accounts,.account_count=x->run.account_count,
        .bundled=(const char (*)[64])x->run.bundled,.bundled_count=x->run.bundled_count};
}

/* ---- journal ----------------------------------------------------------- */
static int no_proof(void *ctx,const uint8_t *p,bool after) { (void)ctx; (void)p; (void)after; return 0; }
static int no_pin(void *ctx,const uint8_t *p,bool hold) { (void)ctx; (void)p; (void)hold; return 0; }
static int fence(struct exec *x,bool on) { return x->bound ? nl_fat_fence(&x->adapter,on) : on ? -FS_EINVAL : 0; }
static int load_run(struct exec *x)
{
    size_t n=0; int e=read_file(x,NL_EXEC_RUN,x->file,RUN_BYTES,&n);
    if(!e) e=run_decode(x->file,n,&x->run);
    if(e) return e;
    sha256(x->file+64,56,x->identity); sha256(x->file,n,x->run_digest);
    x->have_run=true; plan_bind(x); return 0;
}
static int journal_open(struct exec *x,uint32_t anchor,bool mounting)
{
    struct fat_entry *files=fs_contig_alloc(8*sizeof(*files)); if(!files) return -FS_ENOMEM;
    int e=0;
    for(unsigned i=0;!e && i<8;i++) e=fat_lookup(x->v,anchor,journal_names[i],&files[i]);
    if(e==-FS_ENOENT) e=-FS_EUCLEAN;
    struct nl_io hooks={.volume=x->run.volume,.proof=no_proof,.pin=no_pin};
    memcpy(hooks.bridge_sha256,x->identity,32); memcpy(hooks.recovery_sha256,x->run_digest,32);
    if(!e && !mounting && !x->v->readonly) e=fat_commit(x->v);
    if(!e) e=nl_fat_bind(&x->adapter,x->v,files,&hooks,&x->io);
    fs_contig_free(files,8*sizeof(*files));
    if(e) return e;
    x->bound=true;
    e=nl_open(&x->j,&x->io);
    /* A mount settles the intent whatever the volume's dirty state; a volume
     * that stays read-only afterwards is only read. */
    if(!e && !mounting && x->adapter.was_readonly && nl_get64(x->j.checkpoint+80)) e=-FS_EROFS;
    if(!e) e=nl_replay(&x->j);
    return e;
}
static int checkpoint(struct exec *x,unsigned state,unsigned direction,const uint8_t *digest)
{
    struct nl_journal *j=&x->j; uint8_t p[512]; memcpy(p,j->checkpoint,512);
    if(fs_rd32(p+72)==state) return 0;
    uint64_t sequence=nl_get64(p+16); if(sequence==UINT64_MAX) return -EOVERFLOW;
    nl_put64(p+16,sequence+1); fs_wr32(p+72,state); fs_wr32(p+76,direction);
    if(digest) memcpy(p+168,digest,32);
    int e=nl_seal(NL_CHECKPOINT,p,512);
    return e ? e : nl_checkpoint_publish(j,p);
}
static int publish(struct exec *x,unsigned layout)
{
    struct nl_journal *j=&x->j; unsigned admitted;
    if(!nl_admission(j,&admitted)) return admitted==layout ? 0 : -FS_EUCLEAN;
    uint8_t p[512]; memcpy(p,j->selector,512);
    uint64_t sequence=nl_get64(p+16); if(sequence==UINT64_MAX) return -EOVERFLOW;
    nl_put64(p+16,sequence+1);
    if(fs_rd32(j->checkpoint+72)==NL_FINALIZED) nl_put64(p+88,0);
    fs_wr32(p+64,layout); memcpy(p+72,j->checkpoint+72,8);
    nl_put64(p+80,nl_get64(j->checkpoint+16)); memcpy(p+96,j->checkpoint+168,32);
    int e=nl_seal(NL_SELECTOR,p,512);
    return e ? e : nl_publish(j,p);
}
static int journal_create(struct exec *x)
{
    struct fat_volume *v=x->v; uint32_t capacity=2u*x->run.moves+16u;
    if(capacity>NL_LOG_MAX) return -FS_EFBIG;
    int e=purge(x,NL_EXEC_JOURNAL ".NEW",0);
    if(!e) e=make_directories(x,NL_EXEC_JOURNAL ".NEW");
    struct fat_entry *dir=&x->b; if(!e) e=walk(v,NL_EXEC_JOURNAL ".NEW",dir);
    uint8_t c[512]={0},s[512]={0}; uint64_t transaction=nl_get64(x->run.plan)|1u;
    nl_put64(c+16,1); nl_put64(c+24,x->run.volume); nl_put64(c+32,transaction); nl_put64(c+40,1);
    fs_wr32(c+68,1); fs_wr32(c+72,NL_PREPARED); fs_wr32(c+76,1);
    memcpy(c+104,x->run.plan,32); sha256("",0,c+136); memcpy(c+168,x->run.marker,32);
    memcpy(s+16,c+16,32); fs_wr32(s+68,1); fs_wr32(s+72,NL_PREPARED); fs_wr32(s+76,1); nl_put64(s+80,1);
    memcpy(s+96,x->run.marker,32); memcpy(s+128,x->run.plan,32); memcpy(s+160,x->identity,32); memcpy(s+192,x->run_digest,32);
    memcpy(s+224,"/System/VMM.ELF",15); memcpy(s+288,NL_EXEC_RUN,sizeof(NL_EXEC_RUN)-1);
    if(!e) e=nl_seal(NL_CHECKPOINT,c,512);
    if(!e) e=nl_seal(NL_SELECTOR,s,512);
    for(unsigned i=0;!e && i<8;i++) {
        e=fat_create(v,dir->first,journal_names[i],0,&x->c); size_t done=0;
        if(!e && i<4) { e=fat_write(v,&x->c,0,i<2 ? s : c,512,&done); if(!e && done!=512) e=-FS_EIO; }
        else if(!e) e=fat_reserve(v,&x->c,i<6 ? NL_INTENT_BYTES : capacity*NL_INTENT_BYTES); /* metadata only: the journal writes a record before it reads it */
    }
    if(!e) e=fat_commit(v);
    /* One directory-entry rename publishes the complete journal: the loader
     * and the mount probe see NLAY only with both selector copies valid. */
    if(!e) e=rename_file(x,NL_EXEC_JOURNAL ".NEW",NL_EXEC_JOURNAL);
    return e;
}

/* ---- one journalled relocation ------------------------------------------ */
/* The retained log holds every relocation of the run and must always have
 * room for the inverse of each. The dry run sizes it; a tree that needs more
 * (a directory that no longer moves whole) grows both copies between two
 * intents, with ordinary allocation, and the journal is opened again. */
static int reserve_log(struct exec *x,unsigned records)
{
    if(x->j.io.log_capacity>=records) return 0;
    if(records>NL_LOG_MAX) return -FS_ENOSPC;
    uint32_t want=records+32u>NL_LOG_MAX ? NL_LOG_MAX : records+32u;
    int e=fence(x,false);
    if(!e) e=walk(x->v,NL_EXEC_JOURNAL,&x->b);
    for(unsigned i=6;!e && i<8;i++) {
        e=fat_lookup(x->v,x->b.first,journal_names[i],&x->c);
        if(!e && x->c.size<want*NL_INTENT_BYTES) e=fat_reserve(x->v,&x->c,want*NL_INTENT_BYTES);
    }
    if(!e) e=fat_commit(x->v);
    if(e) return e;
    x->bound=false;
    return journal_open(x,x->b.first,false);
}
static int relocate(struct exec *x,const char *from,const char *to,uint64_t reference)
{
    if(strlen(from)>=160 || strlen(to)>=160) return -ENAMETOOLONG;
    struct fat_volume *v=x->v; struct nl_journal *j=&x->j; struct fat_entry *s=&x->a,*d=&x->b;
    char *parent=fs_alloc(NL_PLAN_PATH); if(!parent) return -FS_ENOMEM;
    const char *leaf=split(to,parent); unsigned count=fs_rd32(j->checkpoint+100);
    int e=reserve_log(x,fs_rd32(j->checkpoint+76)==1 ? 2u*(count+1u)+8u : count+1u);
    if(!e) e=fence(x,false);
    if(!e) e=walk(v,parent,d);
    if(!e && !(d->attr&FAT_ATTR_DIR)) e=-FS_ENOTDIR;
    /* A placeholder left by a cut while the target directory was growing. */
    if(!e && !fat_lookup(v,d->first,x->grow,&x->c)) { e=fat_remove(v,&x->c,false); if(!e) e=fat_commit(v); }
    uint8_t *p=x->intent,forward[512];
    if(!e && reference) e=j->io.read(j->io.ctx,NL_LOG0,(reference-1)*NL_INTENT_BYTES,forward,512);
    if(!e && reference && nl_get64(forward+16)!=reference) e=-FS_EUCLEAN;
    for(unsigned attempt=0;!e;attempt++) {
        e=fence(x,true);
        if(!e) e=walk(v,from,s);
        if(e) break;
        memset(p,0,NL_INTENT_BYTES);
        nl_put64(p+16,nl_get64(j->checkpoint+88)+1); memcpy(p+24,j->checkpoint+24,24);
        nl_put64(p+120,reference);
        if(reference) { memcpy(p+80,forward+80,16); memcpy(p+448,forward+448,32); }
        else { nl_put64(p+80,nl_get64(p+16)); nl_put64(p+88,1); sha256(from,strlen(from),p+448); }
        /* 1: a relocation of the plan; 2: an object the inverse returns. */
        nl_put64(p+112,fs_rd32(j->checkpoint+76)==1 ? 1 : 2);
        memcpy(p+128,from,strlen(from)); memcpy(p+288,to,strlen(to));
        e=fat_layout_relocation(v,s,d->first,leaf,p);
        if(e==-FS_EILSEQ && attempt<2) {
            /* Long-name slots without an entry in either directory (a cut
             * ordinary operation, or left there before the migration). */
            unsigned freed=0,more=0; uint32_t from_parent=s->parent;
            e=fence(x,false);
            if(!e) e=fat_layout_orphans(v,from_parent,&freed);
            if(!e) e=fat_layout_orphans(v,d->first,&more);
            if(!e) e=fat_commit(v);
            if(!e && !(freed+more)) e=-FS_EILSEQ;
            continue;
        }
        if(e!=-FS_ENOSPC || attempt>2) break;
        /* No free slot run in the target directory: an ordinary create and
         * delete of a full-length name grows it and leaves the slots free. */
        e=fence(x,false);
        if(!e) e=fat_create(v,d->first,x->grow,0,&x->c);
        if(!e) e=fat_remove(v,&x->c,false);
        if(!e) e=fat_commit(v);
    }
    if(!e) e=nl_seal(NL_INTENT,p,NL_INTENT_BYTES);
    if(!e) e=nl_arm(j,p);
    if(!e) e=nl_replay(j);
    /* fx-inuse round 3: a restart pin of the relocated object is carried to
     * its new slot (vfs_relocation_locked around the turn applies it). The
     * entry keeps its first cluster and creation stamp; an object that
     * cannot be found again keeps no pin (the broker cancels its job). */
    if(!e && v->pin_slots && !walk(v,to,&x->c)) fat_pin_moved(v,s,&x->c);
    fs_free(parent); return e;
}
static void hex32(char *out,uint32_t value)
{ for(unsigned i=0;i<8;i++) out[i]="0123456789abcdef"[(value>>((7-i)*4))&15]; out[8]=0; }

/* ---- forward ------------------------------------------------------------ */
static int forward(struct exec *x)
{
    if(x->forward_complete) return 0;
    struct nl_plan_op *op=&x->op; unsigned steps=0;
    int setup=index_open(x); if(setup) return setup;
    if(!x->cursor) x->cursor=nl_plan_cursor_new();
    if(!x->cursor) return -FS_ENOMEM;
    progress(x,"Moving",fs_rd32(x->j.checkpoint+100),x->run.moves);
    for(;;steps++) {
        int e=fence(x,false);
        if(!e) e=nl_plan_cursor_next(&x->plan,x->cursor,op);
        if(e) return e;
        if(op->kind==NL_PLAN_DONE) { x->forward_complete=true; exec_log("[layout] migration: %u operations in this run, tree complete",steps); return 0; }
        if(op->kind==NL_PLAN_MKDIR) {
            e=make_directories(x,op->source);
            if(!e) e=index_changed(x,NULL,op->source);
        }
        else if(op->kind==NL_PLAN_RMDIR) {
            /* Parked, not deleted: the inverse returns the same directory
             * object (its first cluster is the OWNER proof of a profile). */
            static const char base[]=NL_EXEC_PARK "/D";
            memcpy(x->scratch,base,sizeof(base)-1); hex32(x->scratch+sizeof(base)-1,(uint32_t)(nl_get64(x->j.checkpoint+88)+1));
            e=relocate(x,op->source,x->scratch,0);
            if(!e) e=index_changed(x,op->source,x->scratch);
        } else {
            e=relocate(x,op->source,op->target,0);
            if(!e) e=index_changed(x,op->source,op->target);
        }
        if(e) { memcpy(x->where,op->source,strlen(op->source)+1); return e; }
        progress(x,"Moving",fs_rd32(x->j.checkpoint+100),x->run.moves);
        if(!(steps&15)) fs_service();
    }
}
static int marker_digest(struct exec *x,const char *path,uint8_t digest[32])
{
    size_t n=0; int e=read_file(x,path,x->file,MARKER_MAX,&n);
    if(!e && !n) e=-FS_EUCLEAN;
    if(!e) sha256(x->file,n,digest);
    return e;
}
static int commit(struct exec *x)
{
    struct fat_volume *v=x->v; uint8_t digest[32];
    progress(x,"Committing",0,1);
    int e=fence(x,false);
    if(!e && x->run.account_count && !x->rebound) return WANT_REBIND;
    if(!e && present(v,NL_EXEC_STAGED,&x->c)==1) {
        /* The switch: one directory-entry rename, then the anchor's attributes. */
        e=remove_file(x,NL_MARKER_PATH);
        if(!e) e=rename_file(x,NL_EXEC_STAGED,NL_MARKER_PATH);
    }
    if(!e) e=marker_digest(x,NL_MARKER_PATH,digest);
    if(!e && memcmp(digest,x->run.marker,32)) e=-FS_EUCLEAN;
    if(!e) e=walk(v,"/System",&x->c);
    if(!e && (x->c.attr&(FAT_ATTR_HIDDEN|FAT_ATTR_SYSTEM))!=(FAT_ATTR_HIDDEN|FAT_ATTR_SYSTEM)) {
        e=fat_set_metadata(v,&x->c,x->c.attr|FAT_ATTR_HIDDEN|FAT_ATTR_SYSTEM,0); if(!e) e=fat_commit(v);
    }
    if(!e) e=fence(x,true);
    if(!e && fs_rd32(x->j.checkpoint+72)<NL_METADATA_READY) e=checkpoint(x,NL_METADATA_READY,1,digest);
    if(!e) e=checkpoint(x,NL_TRIAL_NEW,0,0);
    if(!e) e=publish(x,1);
    if(!e) e=fence(x,false);
    if(!e) e=remove_file(x,NL_EXEC_REQUEST);
    if(!e) { progress(x,"Committing",1,1); x->result=NL_EXEC_MIGRATED; exec_log("[layout] migration committed: layout=1 relocations=%u (trial; the journal keeps the inverse)",fs_rd32(x->j.checkpoint+100)); }
    return e;
}

/* ---- inverse ------------------------------------------------------------ */
static int directory_empty(struct exec *x,const char *path)
{ int e=walk(x->v,path,&x->c); return e ? e : !(x->c.attr&FAT_ATTR_DIR) ? -FS_ENOTDIR : !first_child(x->v,x->c.first,&x->a); }
/* Files still below /CiukiOS after the recorded relocations are back were
 * made during the trial: each goes to the layout-0 home of its path when it
 * has one and the name is free there, and stays where it is otherwise.
 * Folders left empty are removed (the run created them). No file is deleted
 * or overwritten. */
static int leftovers(struct exec *x,const char *directory,unsigned depth)
{
    if(depth>48) return 0;
    struct frame { char path[NL_PLAN_PATH],home[NL_PLAN_PATH],name[FS_NAME_BYTES]; } *f=fs_page_alloc();
    if(!f) return -FS_ENOMEM;
    struct fat_entry *entry=fs_alloc(sizeof(*entry));
    int e=entry?walk(x->v,directory,entry):-FS_ENOMEM;
    uint32_t parent=e?0:entry->first,cursor=0;
    while(!e) {
        e=fence(x,false); if(e) break;
        e=fat_next(x->v,parent,&cursor,entry);
        if(e==-FS_ENOENT) { e=0; break; }
        if(e) break;
        if((entry->attr&FAT_ATTR_VOLUME) || !compare(entry->name,".") || !compare(entry->name,"..")) continue;
        bool is_dir=(entry->attr&FAT_ATTR_DIR)!=0;
        memcpy(f->name,entry->name,strlen(entry->name)+1);
        size_t n=strlen(directory),k=strlen(f->name);
        if(n+k+2>NL_PLAN_PATH) continue;
        memcpy(f->path,directory,n); f->path[n]='/'; memcpy(f->path+n+1,f->name,k+1);
        /* Files return one by one, each to the most specific old home of
         * its own path; a directory is only left behind when it is empty. */
        int mapped=!is_dir && strlen(f->path)<160 ? nl_plan_source(&x->plan,f->path,f->home) : 0;
        if(mapped==1 && strlen(f->home)<160 && !present(x->v,f->home,&x->c)) {
            split(f->home,x->scratch);
            e=make_directories(x,x->scratch);
            if(!e) e=relocate(x,f->path,f->home,0);
            if(!e) continue;
            if(e!=-FS_ENOSPC && e!=-FS_EEXIST) break; /* no room in the log or on the volume: it stays */
            if(x->j.poisoned) break;
            e=0;
        }
        if(is_dir) {
            e=leftovers(x,f->path,depth+1); if(e) break;
            e=fence(x,false); if(e) break;
            int empty=directory_empty(x,f->path);
            if(empty==1) { e=walk(x->v,f->path,&x->c); if(!e) e=fat_remove(x->v,&x->c,true); if(!e) e=fat_commit(x->v); if(e) break; }
        }
    }
    if(entry) fs_free(entry);
    fs_page_free(f); return e;
}
static int inverse(struct exec *x)
{
    index_close(x);
    struct nl_journal *j=&x->j; unsigned count=fs_rd32(j->checkpoint+100);
    uint8_t *settled=fs_contig_alloc(NL_LOG_MAX),h[512]; if(!settled) return -FS_ENOMEM;
    char from[160],to[160]; int e=0;
    memset(settled,0,NL_LOG_MAX);
    for(unsigned i=0;!e && i<count;i++) {
        e=j->io.read(j->io.ctx,NL_LOG0,(uint64_t)i*NL_INTENT_BYTES,h,512); if(e) break;
        uint64_t reference=nl_get64(h+120);
        if(nl_get64(h+112)!=1) settled[i]=1;
        if(reference && reference<=count) settled[reference-1]=1;
    }
    for(unsigned i=count;!e && i-->0;) {
        progress(x,"Rolling back",count-1-i,count);
        if(settled[i]) continue;
        e=j->io.read(j->io.ctx,NL_LOG0,(uint64_t)i*NL_INTENT_BYTES,h,512); if(e) break;
        memcpy(to,h+128,160); memcpy(from,h+288,160);
        e=fence(x,false); if(e) break;
        int there=present(x->v,from,&x->c),home=there>0 ? present(x->v,to,&x->c) : 0;
        if(there<0 || home<0) { e=there<0 ? there : home; break; }
        if(!there || home) continue; /* deleted during the trial, or its old name is taken: nothing to return */
        split(to,x->scratch);
        e=make_directories(x,x->scratch);
        if(!e) e=relocate(x,from,to,nl_get64(h+16));
        if(!(i&15)) fs_service();
    }
    if(!e) progress(x,"Rolling back",count,count);
    fs_contig_free(settled,NL_LOG_MAX);
    if(!e && present(x->v,"/CiukiOS",&x->c)==2) {
        e=leftovers(x,"/CiukiOS",0);
        if(!e) e=fence(x,false);
        if(!e && directory_empty(x,"/CiukiOS")==1) e=remove_file(x,"/CiukiOS");
    }
    if(!e) e=fence(x,false);
    if(!e && directory_empty(x,NL_EXEC_PARK)==1) e=remove_file(x,NL_EXEC_PARK);
    return e;
}
static int write_bad(struct exec *x,unsigned blocker,const char *path)
{
    char *text=(char *)x->file; size_t n=0; static const char a[]="blocker=",b[]="\npath=";
    memcpy(text,a,sizeof(a)-1); n=sizeof(a)-1;
    text[n++]=(char)('0'+blocker/10%10); text[n++]=(char)('0'+blocker%10);
    memcpy(text+n,b,sizeof(b)-1); n+=sizeof(b)-1;
    size_t k=strlen(path); memcpy(text+n,path,k); n+=k; text[n++]='\n';
    exec_log("[layout] migration refused or undone: blocker=%u path=%s",blocker,path);
    return write_file(x,NL_EXEC_BAD,text,n);
}
static int read_request(struct exec *x,struct nl_exec_request *r)
{
    uint8_t record[512]; size_t n=0; int e=read_file(x,NL_EXEC_REQUEST,record,512,&n);
    if(e==-FS_ENOENT) return 0;
    if(!e && n==512 && !nl_exec_request_decode(record,r)) return 1;
    exec_log("[layout] migration request unreadable error=%d bytes=%u; ignored",e,(unsigned)n);
    return e==-FS_EIO ? e : 0;
}
static int rollback(struct exec *x)
{
    int e=fence(x,true); unsigned state=fs_rd32(x->j.checkpoint+72);
    /* NL_OLD (1) sorts before the run's states: a start cut between the
     * checkpoint OLD and the layout-0 selector only publishes the selector. */
    if(!e && state>=NL_PREPARED && state<=NL_CONFIRMED_NEW) e=checkpoint(x,NL_ROLLBACK_REQUESTED,2,0);
    if(!e && fs_rd32(x->j.checkpoint+72)==NL_ROLLBACK_REQUESTED) e=checkpoint(x,NL_ROLLING_BACK,2,0);
    if(!e && fs_rd32(x->j.checkpoint+72)==NL_ROLLING_BACK) {
        e=fence(x,false);
        /* Layout 0 again from here on: the views go first. The marker of a
         * committed run is kept under another name: its rows are the map the
         * profile service needs to restore what it rewrote during the trial. */
        if(!e && present(x->v,NL_MARKER_PATH,&x->c)==1) {
            e=remove_file(x,NL_EXEC_UNDONE);
            if(!e) e=rename_file(x,NL_MARKER_PATH,NL_EXEC_UNDONE);
        }
        if(!e) e=remove_file(x,NL_EXEC_STAGED);
        if(!e) e=inverse(x);
        if(!e && x->run.account_count && !x->unbound) return WANT_UNBIND;
        if(!e) e=fence(x,true);
        if(!e) e=checkpoint(x,NL_OLD,0,0);
    }
    if(!e) e=publish(x,0);
    if(!e) e=fence(x,false);
    return e;
}

/* ---- start -------------------------------------------------------------- */
static int stage_marker(struct exec *x,const struct nl_namespace *views,unsigned builtin)
{
    static const char header[]="CIUKI-NATIVE-LAYOUT 1\n"; char *text=(char *)x->file; size_t n=sizeof(header)-1;
    memcpy(text,header,n);
    const char *last=0;
    for(;;) { /* rows in case-folded source order */
        const struct nl_ns_view *next=0;
        for(unsigned i=builtin;i<views->count;i++) {
            const struct nl_ns_view *w=views->views[i];
            if(last && compare(w->source,last)<=0) continue;
            if(!next || compare(w->source,next->source)<0) next=w;
        }
        if(!next) break;
        size_t a=strlen(next->source),b=strlen(next->target);
        if(n+a+b+16>MARKER_MAX) return -FS_EFBIG;
        memcpy(text+n,"view\t",5); n+=5; memcpy(text+n,next->source,a); n+=a; text[n++]='\t';
        memcpy(text+n,next->target,b); n+=b; text[n++]='\n'; last=next->source;
    }
    memcpy(text+n,"end\n",4); n+=4;
    sha256(text,n,x->run.marker);
    return write_file(x,NL_EXEC_STAGED,text,n);
}
static int start(struct exec *x,const struct nl_exec_request *request)
{
    struct fat_volume *v=x->v; struct run *r=&x->run; int e=0;
    progress(x,"Planning",0,1);
    if(x->generations_error) return x->generations_error;
    if(request->volume!=x->volume || (x->generations_known && (!request->generations ||
        (request->accounts!=x->accounts_generation || request->owners!=x->owners_generation)))) {
        /* The accounts changed after the request was sealed: the update
         * agent seals a new one in the running system. */
        e=write_bad(x,NL_EXEC_BLOCK_STALE,"/");
        if(!e) e=remove_file(x,NL_EXEC_REQUEST);
        x->result=NL_EXEC_REFUSED; return e;
    }
    r->volume=x->volume; r->generations=x->generations_known; r->accounts_generation=x->accounts_generation;
    r->owners_generation=x->owners_generation; memcpy(r->update,request->update,32); r->bundled_count=0;
    size_t n=0; e=read_file(x,NL_EXEC_BUNDLED,x->file,NL_PLAN_BUNDLED*64u,&n);
    if(e==-FS_ENOENT) { e=0; n=0; }
    for(size_t at=0;!e && at<n;) {
        size_t end=at; while(end<n && x->file[end]!='\n') end++;
        size_t k=end-at; if(k && x->file[at+k-1]=='\r') k--;
        if(k) {
            if(k>=64 || r->bundled_count==NL_PLAN_BUNDLED || x->file[at]!='/') { e=-FS_EUCLEAN; break; }
            memset(r->bundled[r->bundled_count],0,64); memcpy(r->bundled[r->bundled_count++],x->file+at,k);
        }
        at=end+1;
    }
    if(e) return e;
    plan_bind(x);
    struct nl_namespace *views=fs_contig_alloc(sizeof(*views)); struct nl_plan_survey *survey=fs_contig_alloc(sizeof(*survey));
    e=views && survey ? 0 : -FS_ENOMEM; unsigned builtin=0; bool initialized=false;
    if(!e) { nl_namespace_init(views,1); initialized=true; e=nl_namespace_defaults(views); builtin=views->count; }
    if(!e) e=index_open(x);
    if(!e) e=nl_plan_survey(&x->plan,views,survey);
    index_close(x); /* staging creates journal/park names before execution */
    if(!e) progress(x,"Planning",1,1);
    if(!e && !survey->blocker) {
        bool known=false; uint32_t free_clusters=fat_free_estimate(v,&known);
        uint64_t need=((uint64_t)(2u*survey->moves+16u)*2u+2u)*NL_INTENT_BYTES+4u*MARKER_MAX;
        if(2u*survey->moves+16u>NL_LOG_MAX || (known && (uint64_t)free_clusters*v->spc*512u<need)) {
            survey->blocker=NL_EXEC_BLOCK_SPACE; survey->path[0]='/'; survey->path[1]=0;
        }
    }
    if(!e && survey->blocker) {
        e=write_bad(x,survey->blocker,survey->path);
        if(!e) e=remove_file(x,NL_EXEC_REQUEST);
        x->result=NL_EXEC_REFUSED;
    } else if(!e) {
        r->moves=survey->moves; memcpy(r->plan,survey->sha256,32);
        e=make_directories(x,"/System/Update");
        if(!e) e=remove_file(x,NL_EXEC_UNDONE);
        if(!e) e=stage_marker(x,views,builtin);
        if(!e) { n=run_encode(r,x->file); sha256(x->file+64,56,x->identity); sha256(x->file,n,x->run_digest); e=write_file(x,NL_EXEC_RUN,x->file,n); }
        /* The previous kernel cannot read a moved tree: no loader may reach it
         * until the inverse has run. It is set aside, not deleted. */
        if(!e && present(v,NL_EXEC_OLD_KERNEL,&x->c)==1) {
            e=remove_file(x,NL_EXEC_OLD_KERNEL_ASIDE);
            if(!e) e=rename_file(x,NL_EXEC_OLD_KERNEL,NL_EXEC_OLD_KERNEL_ASIDE);
        }
        if(!e) e=make_directories(x,NL_EXEC_PARK);
        if(!e) e=journal_create(x);
        if(e==-FS_ENOSPC) { /* nothing has moved: refuse instead of retrying at every start */
            (void)purge(x,NL_EXEC_JOURNAL ".NEW",0);
            e=write_bad(x,NL_EXEC_BLOCK_SPACE,"/");
            if(!e) e=remove_file(x,NL_EXEC_REQUEST);
            x->result=NL_EXEC_REFUSED;
        } else if(!e) { x->have_run=true; exec_log("[layout] migration prepared: relocations=%u accounts=%u bundled=%u",r->moves,r->account_count,r->bundled_count); }
    }
    if(initialized) nl_namespace_free(views);
    if(views) fs_contig_free(views,sizeof(*views));
    if(survey) fs_contig_free(survey,sizeof(*survey));
    return e;
}
/* Nothing is journalled any more: remove what a finished or abandoned run left. */
static int settle(struct exec *x,const struct nl_exec_request *request,bool requested)
{
    struct fat_volume *v=x->v;
    int e=purge(x,NL_EXEC_JOURNAL ".NEW",0);
    bool finished=!e && present(v,NL_EXEC_JOURNAL ".OLD",&x->c)==2;
    if(!e) e=purge(x,NL_EXEC_JOURNAL ".OLD",0);
    if(e) return e;
    if(present(v,NL_MARKER_PATH,&x->c)==1) {
        e=remove_file(x,NL_EXEC_RUN);
        if(!e) e=remove_file(x,NL_EXEC_STAGED);
        if(!e) e=purge(x,NL_EXEC_PARK,0);
        if(!e) e=remove_file(x,NL_EXEC_OLD_KERNEL_ASIDE);
        if(!e && requested) e=remove_file(x,NL_EXEC_REQUEST);
        if(!e && finished) x->result=NL_EXEC_FINALIZED;
        return e;
    }
    if(requested && request->action==NL_EXEC_MIGRATE) return x->have_accounts ? start(x,request) : WANT_ACCOUNTS;
    e=remove_file(x,NL_EXEC_RUN);
    if(!e) e=remove_file(x,NL_EXEC_STAGED);
    if(!e && present(v,NL_EXEC_OLD_KERNEL_ASIDE,&x->c)==1 && !present(v,NL_EXEC_OLD_KERNEL,&x->c))
        e=rename_file(x,NL_EXEC_OLD_KERNEL_ASIDE,NL_EXEC_OLD_KERNEL);
    if(!e && finished) { x->result=NL_EXEC_ROLLED_BACK; x->user_rollback=requested && request->action==NL_EXEC_ROLLBACK; }
    if(!e && requested) e=remove_file(x,NL_EXEC_REQUEST);
    return e;
}
static int retire_journal(struct exec *x)
{
    int e=fence(x,false);
    x->bound=false; x->have_run=false;
    if(!e) e=purge(x,NL_EXEC_JOURNAL ".OLD",0);
    if(!e) e=rename_file(x,NL_EXEC_JOURNAL,NL_EXEC_JOURNAL ".OLD");
    return e;
}
/* One pass under the exclusive reservation: 0 finished, WANT_* (a step that
 * needs the ACCOUNT/OWNER lane through a table), or -errno. */
static int run(struct exec *x)
{
    struct fat_volume *v=x->v; struct nl_exec_request request={0};
    if(v->type!=32 || !v->mounted) return 0;
    if(x->bound) { int e=fence(x,false); if(e) return e; }
    int requested=read_request(x,&request); if(requested<0) return requested;
    for(;;) {
        int journal=x->bound ? 2 : present(v,NL_EXEC_JOURNAL,&x->c); if(journal<0) return journal;
        if(journal==1) return -FS_EUCLEAN;
        if(!journal) {
            if(v->readonly) return 0;
            int e=settle(x,&request,requested==1);
            if(e || present(v,NL_EXEC_JOURNAL,&x->c)!=2) return e;
            continue; /* started: run the new journal */
        }
        int e=0;
        if(!x->bound) {
            if(!x->have_run) e=load_run(x);
            if(e==-FS_ENOENT) e=-FS_EUCLEAN;
            if(!e && x->run.volume!=x->volume) e=-ESTALE;
            if(e==-ESTALE) exec_log("[layout] migration journal belongs to another volume or account state; refused");
            if(!e) e=walk(v,NL_EXEC_JOURNAL,&x->c);
            if(!e) e=journal_open(x,x->c.first,false);
            /* After TRIAL_NEW accounts can legitimately change. A retained
             * inverse must use current OWNER records, never reject an idle
             * native boot just because its account generation advanced. */
            unsigned opened_state=fs_rd32(x->j.checkpoint+72);
            if(!e && opened_state>=NL_PREPARED && opened_state<=NL_METADATA_READY) {
                if(x->generations_error) e=x->generations_error;
                else if(x->run.generations && x->generations_known &&
                        (x->run.accounts_generation!=x->accounts_generation ||
                         x->run.owners_generation>x->owners_generation)) e=-ESTALE;
            }
            if(e) return e;
        }
        if(x->adapter.was_readonly) { unsigned layout; return nl_admission(&x->j,&layout) ? -FS_EROFS : 0; }
        unsigned state=fs_rd32(x->j.checkpoint+72);
        bool asked=requested==1 && request.action==NL_EXEC_ROLLBACK,undo=asked || x->force_undo;
        if(state==NL_PREPARED || state==NL_MOVING) {
            if(!undo) {
                e=forward(x);
                if(!e) return commit(x);
                if(x->j.poisoned || e==-FS_EIO || e==-FS_EUCLEAN || e==-FS_ENOMEM) return e;
                /* The plan cannot be completed on this tree (no room, a name
                 * taken since the dry run): undo it rather than stop the machine. */
                exec_log("[layout] migration step failed error=%d path=%s; undoing",e,x->where);
                x->blocker=NL_EXEC_BLOCK_FAILED;
            }
            e=rollback(x);
        } else if(state==NL_METADATA_READY) return commit(x);
        else if(state==NL_TRIAL_NEW || state==NL_CONFIRMED_NEW) {
            e=fence(x,true);
            if(!e) e=publish(x,1);
            if(!e && undo) e=rollback(x);
            else if(!e && requested==1 && request.action==NL_EXEC_FINALIZE) {
                e=checkpoint(x,NL_CONFIRMED_NEW,0,0);
                if(!e) e=checkpoint(x,NL_FINALIZED,0,0);
                if(!e) e=publish(x,1);
                if(!e) e=retire_journal(x);
                if(!e) continue;
            } else if(!e) { e=fence(x,false); if(!e && requested==1) e=remove_file(x,NL_EXEC_REQUEST); return e; }
        } else if(state==NL_ROLLBACK_REQUESTED || state==NL_ROLLING_BACK || state==NL_OLD) e=rollback(x);
        else if(state==NL_FINALIZED) { e=fence(x,true); if(!e) e=publish(x,1); if(!e) e=retire_journal(x); if(!e) continue; }
        else e=-FS_EUCLEAN;
        if(e) return e;
        /* Layout 0 is selected again. A run that was not undone on request
         * is not retried at every start: the reason stays for the agent. */
        if(!asked) {
            if(!x->where[0]) { x->where[0]='/'; x->where[1]=0; }
            e=write_bad(x,x->blocker ? x->blocker : NL_EXEC_BLOCK_FAILED,x->where);
            if(!e) e=remove_file(x,NL_EXEC_REQUEST);
            requested=0;
        }
        if(!e) e=retire_journal(x);
        if(e) return e;
    }
}

/* ---- entry points ------------------------------------------------------- */
static struct { struct vfs *vfs; unsigned drive; bool valid; int layout; } verdict;
static struct exec *exec_new(struct vfs *vfs,unsigned drive,struct fat_volume *v,uint64_t volume)
{
    struct exec *x=fs_contig_alloc(sizeof(*x)); if(!x) return 0;
    memset(x,0,sizeof(*x)); x->vfs=vfs; x->drive=drive; x->v=v; x->volume=volume;
    memset(x->grow,'a',240); memcpy(x->grow,"~nlgrow~",8); memcpy(x->grow+236,".tmp",5);
    x->intent=fs_contig_alloc(NL_INTENT_BYTES); x->file=fs_contig_alloc(MARKER_MAX);
    if(!x->intent || !x->file) {
        if(x->intent) fs_contig_free(x->intent,NL_INTENT_BYTES);
        if(x->file) fs_contig_free(x->file,MARKER_MAX);
        fs_contig_free(x,sizeof(*x)); return 0;
    }
    return x;
}
static void exec_free(struct exec *x)
{ index_close(x); nl_plan_cursor_free(x->cursor); nl_fat_unbind(&x->adapter); fs_contig_free(x->intent,NL_INTENT_BYTES); fs_contig_free(x->file,MARKER_MAX); fs_contig_free(x,sizeof(*x)); }
static int locked_run(struct exec *x)
{
    vfs_lock(x->vfs,0); vfs_reserve_locked(x->vfs,vfs_drive_mask(x->drive)); vfs_tag_locked(x->vfs,"layout");
    /* fx-inuse round 3: the restart pins of this volume, carried with the
     * objects the turn relocates. Without memory for the record the turn
     * still runs; the pins of relocated objects then name their old slots
     * and the broker cancels those jobs (fail-closed). */
    if(!vfs_relocation_locked(x->vfs,x->v,true)) exec_log("[layout] migration: restart pins not carried error=%d",-FS_ENOMEM);
    int e=x->vfs->volumes[x->drive]==x->v ? VFS_IO(x->vfs,run(x)) : -FS_ENOENT;
    if(e>0 && x->bound) { int f=VFS_IO(x->vfs,fence(x,false)); if(f) e=f; }
    if(e<=0) {
        /* The verdict the probe asks for; a mixed tree is never served. */
        verdict.vfs=x->vfs; verdict.drive=x->drive; verdict.valid=true;
        unsigned layout=0; bool journal=x->bound || VFS_IO(x->vfs,present(x->v,NL_EXEC_JOURNAL,&x->c))!=0;
        if(!journal) verdict.layout=-FS_ENOENT;
        else if(e<0) verdict.layout=e;
        else if(!x->bound) verdict.layout=-FS_EAGAIN;
        else { int a=nl_admission(&x->j,&layout); verdict.layout=a ? a : (int)layout; }
        if(journal && verdict.layout<0) x->v->layout_recovery=true;
        else if(x->bound) (void)VFS_IO(x->vfs,fence(x,false));
        vfs_lookup_changed_locked(x->vfs);
    }
    vfs_relocation_locked(x->vfs,x->v,false);
    vfs_unlock(x->vfs);
    return e;
}
int nl_exec_boot(struct vfs *vfs,unsigned drive,uint64_t volume,unsigned *result,bool *user_rollback)
{
    if(!vfs || drive>=26 || !result) return -FS_EINVAL;
    *result=NL_EXEC_IDLE; if(user_rollback) *user_rollback=false;
    verdict.valid=false;
    struct fat_volume *v=vfs->volumes[drive]; if(!v) return -FS_ENOENT;
    struct exec *x=exec_new(vfs,drive,v,volume); struct vfs_table *t=fs_contig_alloc(sizeof(*t));
    int e=x && t ? vfs_table_init(vfs,t,drive) : -FS_ENOMEM; bool table=!e;
    if(!e && native_layout_generations) {
        int g=native_layout_generations(t,&x->accounts_generation,&x->owners_generation);
        if(!g) x->generations_known=true;
        else if(g!=-ENOENT) x->generations_error=g;
    }
    for(unsigned turn=0;!e && turn<8;turn++) {
        e=locked_run(x);
        if(e==WANT_ACCOUNTS) {
            unsigned count=0;
            e=native_layout_accounts ? native_layout_accounts(t,x->run.accounts,NL_PLAN_ACCOUNTS,&count) : -ENOENT;
            if(e==-ENOENT) { e=0; count=0; } /* an unprovisioned volume has no profiles to move */
            if(e) exec_log("[layout] migration: account roots unavailable error=%d; not started",e);
            x->run.account_count=count; x->have_accounts=true;
        } else if(e==WANT_REBIND || e==WANT_UNBIND) {
            bool back=e==WANT_UNBIND;
            e=native_layout_rebind ? native_layout_rebind(t,x->run.accounts,x->run.account_count,back) : 0;
            if(e) exec_log("[layout] migration: OWNER roots not rebound error=%d inverse=%u",e,back ? 1u : 0u);
            if(back) x->unbound=true; else x->rebound=true;
            /* Undo instead of stopping on a tree OWNER refuses. */
            if(e && !back) { x->blocker=NL_EXEC_BLOCK_FAILED; x->force_undo=true; e=0; }
        } else break;
    }
    if(e>0) e=-FS_ELOOP;
    if(x) { *result=x->result; if(user_rollback) *user_rollback=x->user_rollback; }
    if(e) exec_log("[layout] migration executor error=%d",e);
    if(table) vfs_table_destroy(t);
    if(t) fs_contig_free(t,sizeof(*t));
    if(x) exec_free(x);
    return e;
}
int nl_exec_admission(struct vfs *vfs,unsigned drive,unsigned *layout)
{
    if(!verdict.valid || verdict.vfs!=vfs || verdict.drive!=drive) return -FS_EAGAIN;
    if(verdict.layout<0) return verdict.layout;
    *layout=(unsigned)verdict.layout; return 0;
}
/* fat_layout_probe found NLAY while mounting: settle the one durable intent
 * before any ownership scan can reclaim a chain that is between two names. */
int native_layout_mount_recover(struct fat_volume *v,uint32_t anchor)
{
    if(!v->dev->write || !blkdev_durable(v->dev)) return 0; /* nothing is reclaimed read-only; the probe withholds it */
    struct exec *x=exec_new(0,0,v,0); if(!x) return -FS_ENOMEM;
    if(v->ro_reasons&FAT_RO_REQUEST) { exec_free(x); return 0; }
    int e=load_run(x);
    if(e==-FS_ENOENT) e=-FS_EUCLEAN;
    if(!e) e=journal_open(x,anchor,true);
    if(x->bound) { int f=fence(x,false); if(!e) e=f; }
    if(e) exec_log("[layout] migration journal not replayed at mount error=%d",e);
    exec_free(x); return e;
}

/* ---- update agent side --------------------------------------------------- */
static void drive_path(char out[80],unsigned drive,const char *path)
{ out[0]=(char)('A'+drive); out[1]=':'; memcpy(out+2,path,strlen(path)+1); }
int nl_exec_request_write(struct vfs_table *t,unsigned drive,const struct nl_exec_request *r)
{
    uint8_t record[512]; char path[80]; nl_exec_request_encode(r,record); drive_path(path,drive,NL_EXEC_REQUEST);
    int fd=vfs_open(t,path,VFS_WRITE|VFS_CREATE|VFS_TRUNCATE,VFS_DENY_ALL,0); if(fd<0) return fd;
    size_t done=0; int e=vfs_write(t,fd,record,512,&done);
    if(!e && done!=512) e=-FS_EIO;
    if(!e) e=vfs_commit(t,fd);
    int closed=vfs_close(t,fd); return e ? e : closed;
}
int nl_exec_trial(struct vfs_table *t,unsigned drive)
{
    char path[80]; struct fat_entry e; drive_path(path,drive,NL_EXEC_JOURNAL);
    int r=vfs_stat(t,path,&e);
    return !r ? ((e.attr&FAT_ATTR_DIR) ? 1 : -FS_EUCLEAN) : r==-FS_ENOENT || r==-FS_ENOTDIR ? 0 : r;
}

#ifndef FS_HOST
#include <ciuki/storage.h>
#include <ciuki/boot_info.h>
#include <ciuki/bootstat.h>
#include <ciuki/reboot.h>
#include <ciuki/task.h>
#include <ciuki/update.h>
extern struct ciuki_boot_info g_boot;
static bool released;
bool native_migrate_hold(void) { return !released; }
void native_migrate_boot(void)
{
    struct storage *s=storage_get();
    struct storage_volume *v=s && s->ready && !s->stopped ? storage_volume(s,2) : 0;
    /* The same volume identity OWNER binds (owner_system_boot). */
    uint64_t volume=0;
    if(v && v->present && !v->error && !v->optical && v->partition && v->fat.type==32 &&
       v->part.start && v->part.start<=UINT32_MAX && v->fat.volume_serial) volume=v->part.start<<32|v->fat.volume_serial;
    if(!volume || s->setup_mode || !s->vfs.volumes[2] || (g_boot.flags&CBI_F_TEST_REQUEST)) { released=true; return; }
    /* The write session of a large volume opens after its integrity gate. */
    for(unsigned waited=0;waited<60000 && v->fat.readonly && !v->error && !s->writer_error;waited+=100) task_sleep_ms(100);
    unsigned result=NL_EXEC_IDLE; bool user=false; uint32_t began=fs_now_ms();
    int e=nl_exec_boot(&s->vfs,2,volume,&result,&user);
    if(result!=NL_EXEC_IDLE || e) klog("[layout] migration executor result=%u error=%d ms=%u",result,e,fs_now_ms()-began);
    if(result!=NL_EXEC_IDLE && update_watchdog_suspend) update_watchdog_suspend();
    released=true;
    if(!e && result==NL_EXEC_ROLLED_BACK && user && !bootstat_update_request_fallback()) {
        /* The owner asked for the previous version: its files are restored
         * by the previous kernel, which the loader now starts. */
        int sync=storage_sync();
        klog("[layout] restarting into the previous version sync=%d",sync);
        kernel_reboot();
    }
}
#endif
