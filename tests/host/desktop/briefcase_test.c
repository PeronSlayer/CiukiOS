/* SPDX-License-Identifier: MIT */
#include <unistd.h>
#include <fcntl.h>
#include "../../../apps/accessories/briefcase.h"
#include "../../../apps/files/backup.h"
#include "../../../apps/files/operations.h"
#include "../../../src/kernel/include/ciuki/sha256.h"
#include "acc_test.h"
#include <errno.h>
#include <sys/stat.h>
#include <poll.h>

static const struct fm_vfs *native;
static const char *root;
static int write_fail,sync_fail,rename_step,catalog_fail,cat_fd=-1;
static int mutate_source;
static int original_error;
static void put(const char *,const char *);
static char real[2][4096]; static unsigned slot;
static const char *mapped(const char *p) { char *s=real[slot++%2]; snprintf(s,4096,"%s%s",root,p); return s; }
static int statp(void *c,const char *p,struct fm_meta *m) { (void)c;if(original_error && !strncmp(p,"/original/",10))return original_error;return native->stat_path(NULL,mapped(p),m); }
static int mk(void *c,const char *p) { (void)c; return native->mkdir(NULL,mapped(p)); }
static int rm(void *c,const char *p) { (void)c; return native->unlink(NULL,mapped(p)); }
static int rmd(void *c,const char *p) { (void)c; return native->rmdir(NULL,mapped(p)); }
static int ls(void *c,const char *p,unsigned flags,fm_emit emit,void *arg) { (void)c; return native->list(NULL,mapped(p),flags,emit,arg); }
static int rd(void *c,int fd,void *p,unsigned n) { (void)c; return native->read(NULL,fd,p,n>137 ? 137 : n); }
static int wr(void *c,int fd,const void *p,unsigned n) { (void)c; if (write_fail) { write_fail=0; return 0; } return native->write(NULL,fd,p,n>97 ? 97 : n); }
static int sync_skip;   /* fx-bigfolders round 2: the big-folder case does not wait for the host disk 4,200 times */
static int syn(void *c,int fd) { (void)c; if (sync_fail || (catalog_fail && fd==cat_fd)) { sync_fail=catalog_fail=0; return -EIO; } return sync_skip ? 0 : native->sync(NULL,fd); }
static int cls(void *c,int fd) { (void)c; if (fd==cat_fd) cat_fd=-1; return native->close(NULL,fd); }
static int op(void *c,const char *p,int create) {
    (void)c;
    if (!create && mutate_source && !strcmp(p,"/original/notes.txt") && !--mutate_source) put(p,"racing edit");
    int fd=native->open(NULL,mapped(p),create); if (create && strstr(p,".ciuki-briefcase.stage-")) cat_fd=fd; return fd;
}
static int ren(void *c,const char *a,const char *b) { (void)c; if (rename_step && !--rename_step) return -EIO; const char *x=mapped(a),*y=mapped(b); return native->rename(NULL,x,y); }
static const struct fm_vfs fs={.list=ls,.stat_path=statp,.mkdir=mk,.rename=ren,.unlink=rm,.rmdir=rmd,.open=op,.read=rd,.write=wr,.sync=syn,.close=cls};
static void put(const char *path,const char *s)
{
    FILE *f=fopen(mapped(path),"wb"); assert(f); assert(fwrite(s,1,strlen(s),f)==strlen(s)); assert(!fclose(f));
}
static void expect(const char *path,const char *s)
{
    FILE *f=fopen(mapped(path),"rb"); assert(f); char b[4096]; size_t n=fread(b,1,sizeof(b),f); assert(!ferror(f)); assert(!fclose(f)); assert(n==strlen(s) && !memcmp(s,b,n));
}
static void status(struct briefcase *b,enum bc_status s) { assert(!bc_refresh(b)); assert(b->entries[0].status==s); }
#define MANY 5000u
static unsigned many_calls;
static int many_each(void *ctx,const char *path,du_file_emit emit,void *sink)
{
    (void)ctx; many_calls++;
    if (strcmp(path,"/")) return 0;
    struct du_file_entry *e=calloc(1,sizeof(*e)); assert(e); int r=0;
    for (unsigned k=0;k<MANY && !r;k++) { snprintf(e->name,sizeof(e->name),"scan%04u.tif",(k*7u)%MANY); e->size=k; e->attributes=DU_FILE_ATTR_KNOWN; r=emit(sink,e); }
    free(e); return r;
}
static void event(struct du_ui *u,struct bc_app *a,int type,int id,int index,const char *text)
{ struct du_event e={.type=type,.id=id,.index=index,.text=text}; bc_event(u,&e,a); }
static int cancel_checkpoint(void *ctx)
{ unsigned *calls=ctx;return ++*calls>=4 ? -ECANCELED : 0; }
static void cancel_pump(void *ctx)
{
    struct bc_app *a=ctx;assert(a->busy);
    /* A queued second mutation must not reenter the model. Escape cancels. */
    event(a->ui,a,DU_EV_DIALOG,BC_D_SPLIT,0,NULL);
    at_tap(a->ui,DU_KEY_ESC);
}
static void model(void)
{
    struct briefcase b={0},other={0};
    assert(bc_open(&b,&fs,"/not-there",1)==-ENOENT);
    assert(bc_open(&b,&fs,"/case/../case",1)==-EINVAL);
    assert(!bc_open(&b,&fs,"/case",1));
    put("/original/notes.txt","initial");
    int first=bc_add(&b,"/original/notes.txt"); if (first) fprintf(stderr,"first add: %d\n",first);
    assert(!first); expect("/case/notes.txt","initial"); status(&b,BC_CURRENT);
    assert(bc_add(&b,"/original/notes.txt")==-EEXIST);
    assert(bc_add(&b,"/case/notes.txt")==-EINVAL);
    /* Same length and identical timestamps are still different contents. */
    struct stat t; assert(!stat(mapped("/original/notes.txt"),&t));
    put("/original/notes.txt","changed"); const struct timespec times[2]={{.tv_sec=t.st_atime},{.tv_sec=t.st_mtime}};
    assert(!utimensat(AT_FDCWD,mapped("/original/notes.txt"),times,0));
    status(&b,BC_FROM_ORIGINAL); assert(!bc_update(&b,0,BC_AUTOMATIC)); expect("/case/notes.txt","changed");
    put("/case/notes.txt","portable edit"); status(&b,BC_TO_ORIGINAL);
    assert(!bc_update(&b,0,BC_AUTOMATIC)); expect("/original/notes.txt","portable edit");
    put("/original/notes.txt","desktop"); put("/case/notes.txt","laptop"); status(&b,BC_CONFLICT);
    assert(bc_update(&b,0,BC_AUTOMATIC)==-EEXIST); expect("/original/notes.txt","desktop"); expect("/case/notes.txt","laptop");
    assert(!bc_update(&b,0,BC_USE_COPY)); expect("/original/notes.txt","laptop");
    put("/original/notes.txt","one"); put("/case/notes.txt","two"); assert(!bc_update(&b,0,BC_USE_ORIGINAL)); expect("/case/notes.txt","one");
    assert(!rm(NULL,"/original/notes.txt")); status(&b,BC_ORIGINAL_MISSING);
    assert(bc_update(&b,0,BC_USE_COPY)==-ENOENT); expect("/case/notes.txt","one");
    put("/original/notes.txt","restored"); assert(!rm(NULL,"/case/notes.txt")); status(&b,BC_COPY_MISSING);
    assert(!bc_update(&b,0,BC_AUTOMATIC)); expect("/case/notes.txt","restored");
    /* Short writes, stalled writes, sync failure and publication rollback. */
    put("/original/notes.txt","must survive");
    write_fail=1; assert(bc_update(&b,0,BC_AUTOMATIC)==-EIO); expect("/case/notes.txt","restored");
    sync_fail=1; assert(bc_update(&b,0,BC_AUTOMATIC)==-EIO); expect("/case/notes.txt","restored");
    rename_step=2; assert(bc_update(&b,0,BC_AUTOMATIC)==-EIO); expect("/case/notes.txt","restored"); expect("/original/notes.txt","must survive");
    assert(!bc_update(&b,0,BC_AUTOMATIC));
    put("/original/notes.txt","copy snapshot"); mutate_source=2;
    assert(bc_update(&b,0,BC_AUTOMATIC)==-EAGAIN); expect("/case/notes.txt","must survive");
    assert(!bc_update(&b,0,BC_AUTOMATIC));
    /* Catalogue failure after data publication is recoverable: equal copies
     * are re-baselined on retry, never treated as a deletion or conflict. */
    put("/original/notes.txt","catalog retry"); catalog_fail=1;
    assert(bc_update(&b,0,BC_AUTOMATIC)==-EIO); expect("/case/notes.txt","catalog retry");
    assert(!bc_update(&b,0,BC_AUTOMATIC));
    assert(!bc_open(&other,&fs,"/case",0));
    put("/original/second.txt","second"); assert(!bc_add(&b,"/original/second.txt"));
    assert(bc_update(&other,0,BC_AUTOMATIC)==-EAGAIN); bc_close(&other);
    put("/case/.ciuki-briefcase.lock",""); assert(bc_split(&b,0)==-EBUSY); assert(bc_open(&other,&fs,"/case",1)==-EBUSY); assert(!rm(NULL,"/case/.ciuki-briefcase.lock"));
    assert(!bc_split(&b,0)); assert(b.count==1); expect("/case/notes.txt","catalog retry"); expect("/original/notes.txt","catalog retry");
    bc_close(&b); assert(!bc_open(&b,&fs,"/case",0)); assert(b.count==1 && !strcmp(b.entries[0].name,"second.txt"));
    original_error=-ENODEV;assert(!bc_open(&other,&fs,"/case",0));assert(!bc_refresh(&other) && other.entries[0].status==BC_UNAVAILABLE);bc_close(&other);original_error=0;
    assert(!mk(NULL,"/case/nested")); assert(bc_open(&other,&fs,"/case/nested",1)==-EINVAL);
    /* Links cannot smuggle a device or an outside file through stat_path. */
    assert(!symlink(mapped("/original/notes.txt"),mapped("/original/link.txt")));
    assert(bc_add(&b,"/original/link.txt")==-EINVAL);
    /* A catalogue checksum covers paths and baseline hashes. */
    const char *p=mapped("/case/" BC_CATALOG); FILE *f=fopen(p,"r+b"); assert(f); assert(!fseek(f,24,SEEK_SET)); int ch=fgetc(f); assert(ch!=EOF); assert(!fseek(f,24,SEEK_SET)); assert(fputc(ch^1,f)!=EOF); assert(!fclose(f));
    assert(bc_open(&other,&fs,"/case",0)==-EINVAL);
    /* Recomputed checksums do not excuse malformed record lengths/paths. */
    f=fopen(mapped("/case/" BC_CATALOG),"rb"); assert(f); uint8_t raw[4096],bad[4096]; size_t bytes=fread(raw,1,sizeof(raw),f); assert(bytes>100 && bytes<sizeof(raw)); assert(!fclose(f));
    raw[24]^=1; /* restore the byte flipped above */
    for (unsigned kind=0;kind<6;kind++) {
        memcpy(bad,raw,bytes);
        if (kind==0) bad[0]^=1;
        if (kind==1) { bad[8]=1; bad[9]=1; }
        if (kind==2) { bad[16]=0xff; bad[17]=0x7f; }
        if (kind==3) bad[64]=0;
        if (kind==4) bad[64]='.';
        if (kind==5) { unsigned n=bad[16]; memcpy(bad+64+n,"/../",4); }
        sha256(bad,bytes-32,bad+bytes-32);
        f=fopen(mapped("/case/" BC_CATALOG),"wb"); assert(f); assert(fwrite(bad,1,bytes,f)==bytes); assert(!fclose(f));
        assert(bc_open(&other,&fs,"/case",0)==-EINVAL);
    }
    bc_close(&b);
}
static int reconcile_error,reconcile_calls;
static int reconciler(void *ctx,const char *document,const char *a,const char *b,const char *out)
{
    (void)ctx;assert(strstr(document,"notes.txt"));reconcile_calls++;
    assert(strrchr(a,'.')&&!strcmp(strrchr(a,'.'),".txt"));assert(strrchr(b,'.')&&!strcmp(strrchr(b,'.'),".txt"));
    assert(strrchr(out,'.')&&!strcmp(strrchr(out,'.'),".txt"));
    expect(a,"desktop merge");expect(b,"portable merge");
    put(out,"combined by application");return reconcile_error;
}
static void application_reconciliation(void)
{
    struct briefcase b={0};assert(!mk(NULL,"/reconciler"));
    put("/original/notes.txt","base");assert(!bc_open(&b,&fs,"/reconciler",1));
    assert(!bc_add(&b,"/original/notes.txt"));
    put("/original/notes.txt","desktop merge");put("/reconciler/notes.txt","portable merge");
    b.reconcile=reconciler;
    reconcile_error=-EIO;assert(bc_update(&b,0,BC_AUTOMATIC)==-EIO);
    expect("/original/notes.txt","desktop merge");expect("/reconciler/notes.txt","portable merge");
    reconcile_error=-ENOSYS;assert(bc_update(&b,0,BC_AUTOMATIC)==-EEXIST);
    reconcile_error=0;assert(!bc_update(&b,0,BC_AUTOMATIC));
    expect("/original/notes.txt","combined by application");expect("/reconciler/notes.txt","combined by application");
    assert(reconcile_calls==3);bc_close(&b);
    assert(!bc_open(&b,&fs,"/reconciler",0));assert(!bc_refresh(&b));assert(b.entries[0].status==BC_CURRENT);bc_close(&b);
    assert(!mk(NULL,"/original/bridgefolder"));put("/original/bridgefolder/notes.txt","base");
    assert(!bc_open(&b,&fs,"/reconciler",0));assert(!bc_add(&b,"/original/bridgefolder"));b.reconcile=reconciler;
    put("/original/bridgefolder/notes.txt","desktop merge");put("/reconciler/bridgefolder/notes.txt","portable merge");
    assert(!bc_update(&b,1,BC_AUTOMATIC));assert(reconcile_calls==4);
    expect("/original/bridgefolder/notes.txt","combined by application");expect("/reconciler/bridgefolder/notes.txt","combined by application");bc_close(&b);
}
static void directories_and_recovery(void)
{
    struct briefcase b={0};
    assert(!mk(NULL,"/folders")); assert(!mk(NULL,"/original/project"));
    assert(!mk(NULL,"/original/project/empty")); assert(!mk(NULL,"/original/project/sub"));
    put("/original/project/sub/data.txt","first");
    assert(!bc_open(&b,&fs,"/folders",1)); assert(!bc_add(&b,"/original/project"));
    expect("/folders/project/sub/data.txt","first");
    struct fm_meta m; assert(!statp(NULL,"/folders/project/empty",&m) && m.type==FM_DIR);
    put("/original/project/new.txt","added"); assert(!bc_update(&b,0,BC_AUTOMATIC));
    expect("/folders/project/new.txt","added");
    assert(!rm(NULL,"/folders/project/sub/data.txt"));
    put("/folders/project/sub/portable.txt","edited offline");
    assert(!bc_update(&b,0,BC_AUTOMATIC));
    assert(statp(NULL,"/original/project/sub/data.txt",&m)==-ENOENT);
    expect("/original/project/sub/portable.txt","edited offline");
    put("/original/project/new.txt","desktop"); put("/folders/project/new.txt","portable");
    assert(bc_update(&b,0,BC_AUTOMATIC)==-EEXIST);
    assert(!bc_update(&b,0,BC_USE_COPY)); expect("/original/project/new.txt","portable");
    /* Reopening must retain every member's baseline. Independent edits on
     * different machines merge; choosing a conflict never loses other edits. */
    bc_close(&b);assert(!bc_open(&b,&fs,"/folders",0));
    put("/original/project/new.txt","desktop independent");
    put("/folders/project/sub/portable.txt","portable independent");
    put("/original/project/desktop-added.txt","new desktop file");
    put("/folders/project/portable-added.txt","new portable file");
    assert(!bc_update(&b,0,BC_AUTOMATIC));
    expect("/folders/project/new.txt","desktop independent");
    expect("/original/project/sub/portable.txt","portable independent");
    expect("/folders/project/desktop-added.txt","new desktop file");
    expect("/original/project/portable-added.txt","new portable file");
    put("/original/project/new.txt","conflict desktop");put("/folders/project/new.txt","conflict portable");
    put("/original/project/desktop-added.txt","keep desktop");
    put("/folders/project/portable-added.txt","keep portable");
    assert(bc_update(&b,0,BC_AUTOMATIC)==-EEXIST);
    expect("/folders/project/desktop-added.txt","new desktop file");
    assert(!bc_update(&b,0,BC_USE_COPY));
    expect("/folders/project/new.txt","conflict portable");
    expect("/folders/project/desktop-added.txt","keep desktop");
    expect("/original/project/portable-added.txt","keep portable");
    /* A deleted directory versus an edited descendant is a conflict. */
    assert(!rm(NULL,"/original/project/sub/portable.txt"));assert(!rmd(NULL,"/original/project/sub"));
    put("/folders/project/sub/portable.txt","edited after delete");
    assert(bc_update(&b,0,BC_AUTOMATIC)==-EEXIST);
    assert(!bc_update(&b,0,BC_USE_COPY));expect("/original/project/sub/portable.txt","edited after delete");
    /* Failure during staging publishes neither side and leaves the baseline
     * usable; a retry is an ordinary member reconciliation. */
    put("/original/project/new.txt","retry member");sync_fail=1;
    assert(bc_update(&b,0,BC_AUTOMATIC)==-EIO);expect("/folders/project/new.txt","conflict portable");
    assert(!bc_update(&b,0,BC_AUTOMATIC));expect("/folders/project/new.txt","retry member");
    put("/original/project/new.txt","cancelled member");unsigned checkpoints=0;
    b.checkpoint=cancel_checkpoint;b.checkpoint_ctx=&checkpoints;
    assert(bc_update(&b,0,BC_AUTOMATIC)==-ECANCELED && checkpoints==4);
    expect("/folders/project/new.txt","retry member");
    b.checkpoint=NULL;assert(!bc_update(&b,0,BC_AUTOMATIC));expect("/folders/project/new.txt","cancelled member");
    /* An interrupted directory replacement restores its previous complete
     * tree; the surviving original is then offered as an ordinary update. */
    assert(!ren(NULL,"/folders/project","/folders/project.bc-backup-0")); bc_close(&b);
    assert(!bc_open(&b,&fs,"/folders",0)); expect("/folders/project/new.txt","cancelled member");
    assert(!ren(NULL,"/folders/" BC_CATALOG,"/folders/" BC_CATALOG ".bc-backup-0")); bc_close(&b);
    assert(!bc_open(&b,&fs,"/folders",0)); assert(b.count==1); bc_close(&b);
    uint32_t dead=INT32_MAX;
    FILE *f=fopen(mapped("/folders/.ciuki-briefcase.lock"),"wb"); assert(f);
    assert(fwrite(&dead,1,sizeof(dead),f)==sizeof(dead)); assert(!fclose(f));
    assert(!bc_open(&b,&fs,"/folders",0)); bc_close(&b);
    /* A live owner is never reclaimed. */
    dead=(uint32_t)getpid(); f=fopen(mapped("/folders/.ciuki-briefcase.lock"),"wb"); assert(f);
    assert(fwrite(&dead,1,sizeof(dead),f)==sizeof(dead)); assert(!fclose(f));
    assert(bc_open(&b,&fs,"/folders",0)==-EBUSY); assert(!rm(NULL,"/folders/.ciuki-briefcase.lock"));
    /* A relationship can change object type; update its member ownership
     * with the same catalogue transaction, including after reopening. */
    assert(!bc_open(&b,&fs,"/folders",0));assert(!mk(NULL,"/original/type-root"));
    assert(!bc_add(&b,"/original/type-root"));unsigned index=b.count-1;
    assert(!rmd(NULL,"/original/type-root"));put("/original/type-root","file replacement");
    assert(!bc_update(&b,index,BC_AUTOMATIC));expect("/folders/type-root","file replacement");
    assert(!b.entries[index].tree && !b.entries[index].members);
    assert(!rm(NULL,"/folders/type-root"));assert(!mk(NULL,"/folders/type-root"));
    put("/folders/type-root/portable.txt","folder replacement");
    assert(!bc_update(&b,index,BC_AUTOMATIC));expect("/original/type-root/portable.txt","folder replacement");
    assert(b.entries[index].tree && b.entries[index].member_count==1);
    bc_close(&b);assert(!bc_open(&b,&fs,"/folders",0));assert(b.entries[index].tree);bc_close(&b);
}

/* Catalogue v1 (no per-replica baselines) still opens: copy = base. */
static void rewrite_catalogue(const char *folder,unsigned version,unsigned trim)
{
    char path[256];snprintf(path,sizeof(path),"%s/" BC_CATALOG,folder);
    FILE *f=fopen(mapped(path),"rb");assert(f);uint8_t raw[8192];size_t bytes=fread(raw,1,sizeof(raw),f);assert(bytes>48&&bytes<sizeof(raw));assert(!fclose(f));
    bytes-=32+trim;raw[12]=(uint8_t)version;sha256(raw,bytes,raw+bytes);bytes+=32;
    f=fopen(mapped(path),"wb");assert(f);assert(fwrite(raw,1,bytes,f)==bytes);assert(!fclose(f));
}
static void legacy_catalogue(void)
{
    struct briefcase b={0};assert(!mk(NULL,"/legacy"));put("/original/legacy.txt","old format");
    assert(!bc_open(&b,&fs,"/legacy",1));assert(!bc_add(&b,"/original/legacy.txt"));bc_close(&b);
    rewrite_catalogue("/legacy",4,0);assert(bc_open(&b,&fs,"/legacy",0)==-EINVAL);
    rewrite_catalogue("/legacy",2,40);assert(bc_open(&b,&fs,"/legacy",0)==-EINVAL); /* truncated v2 section */
    rewrite_catalogue("/legacy",1,0);assert(!bc_open(&b,&fs,"/legacy",0));status(&b,BC_CURRENT);
    put("/original/legacy.txt","new format");status(&b,BC_FROM_ORIGINAL);assert(!bc_update(&b,0,BC_AUTOMATIC));
    bc_close(&b);assert(!bc_open(&b,&fs,"/legacy",0));status(&b,BC_CURRENT);expect("/legacy/legacy.txt","new format");bc_close(&b);
}

/* An earlier Send To catalogue (CIUKBC01, FNV baselines) becomes v3 on
 * first open; the old file is kept as a backup and Files then shares it. */
static uint64_t fnv(const char *s)
{
    uint64_t h=UINT64_C(1469598103934665603),n=strlen(s);
    for(const char *p=s;*p;p++){h^=(uint8_t)*p;h*=UINT64_C(1099511628211);}
    for(unsigned i=0;i<8;i++){h^=(uint8_t)(n>>(8*i));h*=UINT64_C(1099511628211);}
    return h;
}
static void files_record(FILE *f,const char *source,const char *member,uint64_t baseline,unsigned directory)
{
    static uint8_t r[2*FM_PATH+16];memset(r,0,sizeof(r));
    strcpy((char *)r,source);strcpy((char *)r+FM_PATH,member);
    for(unsigned i=0;i<8;i++)r[2*FM_PATH+i]=(uint8_t)(baseline>>(8*i));
    r[2*FM_PATH+8]=(uint8_t)directory;assert(fwrite(r,1,sizeof(r),f)==sizeof(r));
}
static void files_catalogue_conversion(void)
{
    assert(!mk(NULL,"/filescase"));assert(!mk(NULL,"/filescase/tree"));assert(!mk(NULL,"/original/tree"));
    put("/original/plain.txt","desktop new");put("/filescase/plain.txt","synced");          /* copy matches: update copy */
    put("/original/clash.txt","desktop");put("/filescase/clash.txt","laptop");             /* unknown baseline: conflict */
    put("/original/tree/a.txt","a");put("/filescase/tree/a.txt","a laptop");                /* original matches: update original */
    put("/original/tree/b.txt","b");put("/filescase/tree/b.txt","b");
    FILE *f=fopen(mapped("/filescase/" BC_CATALOG),"wb");assert(f);
    uint8_t header[12]={'C','I','U','K','B','C','0','1',5,0,0,0};assert(fwrite(header,1,12,f)==12);
    files_record(f,"/original/plain.txt","plain.txt",fnv("synced"),0);
    files_record(f,"/original/clash.txt","clash.txt",UINT64_MAX,0);
    files_record(f,"/original/tree","tree",0,1);
    files_record(f,"/original/tree/a.txt","tree/a.txt",fnv("a"),0);
    files_record(f,"/original/tree/b.txt","tree/b.txt",fnv("b"),0);
    assert(!fclose(f));
    /* The Files provider's live lock is never taken for a dead process number. */
    f=fopen(mapped("/filescase/.ciuki-briefcase.lock"),"wb");assert(f);
    uint32_t pid=(uint32_t)getpid();uint8_t lockrec[20]={'B','C','L','K'};memcpy(lockrec+4,&pid,4);
    assert(fwrite(lockrec,1,20,f)==20 && !fclose(f));
    struct briefcase b={0};assert(bc_open(&b,&fs,"/filescase",0)==-EBUSY);
    assert(!rm(NULL,"/filescase/.ciuki-briefcase.lock"));
    assert(!bc_open(&b,&fs,"/filescase",0) && b.converted && b.count==3);
    struct fm_meta m;assert(!statp(NULL,"/filescase/" BC_CATALOG ".files-backup",&m));
    assert(!bc_refresh(&b));
    assert(!strcmp(b.entries[0].name,"plain.txt") && b.entries[0].status==BC_FROM_ORIGINAL);
    assert(!strcmp(b.entries[1].name,"clash.txt") && b.entries[1].status==BC_CONFLICT);
    assert(!strcmp(b.entries[2].name,"tree") && b.entries[2].tree && b.entries[2].member_count==2);
    struct bc_member_state *states;unsigned n;
    assert(!bc_member_states(&b,2,&states,&n) && n==2 && states[0].status==BC_TO_ORIGINAL && states[1].status==BC_CURRENT);free(states);
    assert(!bc_update(&b,0,BC_AUTOMATIC));expect("/filescase/plain.txt","desktop new");
    assert(!bc_update(&b,2,BC_AUTOMATIC));expect("/original/tree/a.txt","a laptop");expect("/original/tree/b.txt","b");
    assert(bc_update(&b,1,BC_AUTOMATIC)==-EEXIST);bc_close(&b);
    assert(!bc_open(&b,&fs,"/filescase",0) && !b.converted && b.count==3);bc_close(&b);   /* now a v3 catalogue */
    struct fm_briefcase fb={0};assert(!fm_briefcase_open(&fs,"/filescase",0,&fb) && fb.shared && fb.count==5);fm_briefcase_free(&fb);
}

/* Explorer's Send To and Update Status on a folder made by the Briefcase
 * window go through the same model (one catalogue, one set of baselines). */
static void explorer_shares_model(void)
{
    struct briefcase b={0};assert(!mk(NULL,"/explorer"));assert(!bc_open(&b,&fs,"/explorer",1));bc_close(&b);
    put("/original/sent.doc","sent by explorer");char *paths[]={"/original/sent.doc"};
    assert(!fm_briefcase_add(&fs,"/explorer",paths,1,NULL));expect("/explorer/sent.doc","sent by explorer");
    assert(!bc_open(&b,&fs,"/explorer",0) && b.count==1 && !strcmp(b.entries[0].original,"/original/sent.doc"));bc_close(&b);
    struct fm_briefcase fb={0};enum fm_briefcase_state st;
    assert(!fm_briefcase_open(&fs,"/explorer",0,&fb) && fb.shared && fb.count==1 && !strcmp(fb.records[0].member,"sent.doc"));
    assert(!fm_briefcase_status(&fs,&fb,0,&st,NULL) && st==FM_BC_CURRENT);
    put("/original/sent.doc","desktop edit");assert(!fm_briefcase_status(&fs,&fb,0,&st,NULL) && st==FM_BC_UPDATE_COPY);
    assert(!fm_briefcase_update(&fs,"/explorer",NULL,FM_BC_UPDATE,NULL));expect("/explorer/sent.doc","desktop edit");
    put("/original/sent.doc","desktop");put("/explorer/sent.doc","laptop");
    assert(!fm_briefcase_status(&fs,&fb,0,&st,NULL) && st==FM_BC_CONFLICT);
    assert(!fm_briefcase_update(&fs,"/explorer",NULL,FM_BC_UPDATE,NULL));expect("/original/sent.doc","desktop");   /* Update All skips it */
    assert(fm_briefcase_update(&fs,"/explorer",&fb.records[0],FM_BC_UPDATE,NULL)==-EEXIST);
    assert(!fm_briefcase_update(&fs,"/explorer",&fb.records[0],FM_BC_KEEP_COPY,NULL));expect("/original/sent.doc","laptop");
    struct fm_briefcase_record stale=fb.records[0];strcpy(stale.source,"/original/other.doc");
    assert(fm_briefcase_update(&fs,"/explorer",&stale,FM_BC_UPDATE,NULL)==-EBUSY);
    assert(!fm_briefcase_update(&fs,"/explorer",&fb.records[0],FM_BC_SPLIT,NULL));
    assert(!bc_open(&b,&fs,"/explorer",0) && !b.count);bc_close(&b);expect("/explorer/sent.doc","laptop");
    fm_briefcase_free(&fb);
    /* A folder shows each file with its own state in Update Status. */
    assert(!mk(NULL,"/original/sheet"));put("/original/sheet/x.txt","x");put("/original/sheet/y.txt","y");
    char *folder[]={"/original/sheet"};assert(!fm_briefcase_add(&fs,"/explorer",folder,1,NULL));
    put("/original/sheet/y.txt","y desktop");
    assert(!fm_briefcase_open(&fs,"/explorer",0,&fb) && fb.count==3 && !strcmp(fb.records[0].member,"sheet") && fb.records[0].directory);
    assert(!strcmp(fb.records[1].member,"sheet/x.txt") && !strcmp(fb.records[1].source,"/original/sheet/x.txt") && !strcmp(fb.records[2].member,"sheet/y.txt"));
    assert(!fm_briefcase_status(&fs,&fb,1,&st,NULL) && st==FM_BC_CURRENT);
    assert(!fm_briefcase_status(&fs,&fb,2,&st,NULL) && st==FM_BC_UPDATE_COPY);
    assert(!fm_briefcase_status(&fs,&fb,0,&st,NULL) && st==FM_BC_UPDATE_COPY);
    assert(fm_briefcase_update(&fs,"/explorer",&fb.records[2],FM_BC_SPLIT,NULL)==-EINVAL);
    assert(!fm_briefcase_update(&fs,"/explorer",&fb.records[2],FM_BC_UPDATE,NULL));expect("/explorer/sheet/y.txt","y desktop");
    assert(!fm_briefcase_status(&fs,&fb,2,&st,NULL) && st==FM_BC_CURRENT);
    fm_briefcase_free(&fb);
    /* A new Briefcase made by Send To is the shared model's; a folder of the
     * earlier Files catalogue keeps that provider, and the window says so. */
    put("/original/new.txt","new");char *fresh[]={"/original/new.txt"};
    assert(!fm_briefcase_add(&fs,"/sendto-new",fresh,1,NULL));
    assert(!bc_open(&b,&fs,"/sendto-new",0) && b.count==1 && !strcmp(b.entries[0].name,"new.txt"));bc_close(&b);
    assert(!fm_briefcase_open(&fs,"/status-new",1,&fb) && fb.shared && !fb.count);fm_briefcase_free(&fb);
    files_catalogue_conversion();
}

/* INotifyReplica on Add and SingleChangeHook propagation (reconcil.h). */
static int notify_mode,notify_calls,notify_saved,propagate_mode,propagate_calls;
static char notified[16][2][FM_PATH];
static int notifier(void *ctx,const char *document,const char *replica,const char *other,const char *output)
{
    (void)ctx;assert(document && replica && other);
    if(notify_calls<16){snprintf(notified[notify_calls][0],FM_PATH,"%s",replica);snprintf(notified[notify_calls][1],FM_PATH,"%s",other);}
    notify_calls++;
    if(notify_mode==1)return -ENOSYS;
    if(notify_mode==2)return -EIO;
    if(!output)return 1;
    assert(strstr(replica,".bc-hook-") && strstr(output,".bc-hook-"));
    /* Jet: the original becomes the Design Master, the copy a replica. */
    if(!strncmp(other,"/original/",10)) { put(output,"replica of design master");notify_saved++;return 0; }
    if(notify_mode==3)return 1;
    put(output,"design master");notify_saved++;return 0;
}
static int propagator(void *ctx,const char *document,const char *changed,const char *unchanged)
{
    (void)ctx;(void)document;propagate_calls++;
    assert(strstr(changed,".bc-hook-") && strstr(unchanged,".bc-hook-"));
    if(propagate_mode==1)return -ENOSYS;
    if(propagate_mode==2)return -EIO;
    if(propagate_mode==3)put("/original/hook.txt","racing desktop edit");
    put(unchanged,"converted by reconciler");return 0;
}
static void replica_hooks(void)
{
    struct briefcase b={0};assert(!mk(NULL,"/hooks"));
    put("/original/hook.txt","database");assert(!bc_open(&b,&fs,"/hooks",1));
    b.notify=notifier;
    assert(!bc_add(&b,"/original/hook.txt"));
    assert(notify_calls==2 && !strcmp(notified[1][1],"/original/hook.txt") && !strcmp(notified[0][1],"/hooks/hook.txt"));
    expect("/original/hook.txt","design master");expect("/hooks/hook.txt","replica of design master");
    assert(!b.notify_error);
    /* Replicas that differ by design are up to date, also after reopening. */
    status(&b,BC_CURRENT);bc_close(&b);assert(!bc_open(&b,&fs,"/hooks",0));status(&b,BC_CURRENT);
    /* One changed side: without SingleChangeHook the bit copy; with it, the
     * reconciler updates a private snapshot of the unchanged replica. */
    put("/hooks/hook.txt","portable replica edit");status(&b,BC_TO_ORIGINAL);
    b.propagate=propagator;propagate_mode=1;
    assert(!bc_update(&b,0,BC_AUTOMATIC));expect("/original/hook.txt","portable replica edit");assert(propagate_calls==1);
    put("/original/hook.txt","desktop edit");status(&b,BC_FROM_ORIGINAL);
    propagate_mode=2;assert(bc_update(&b,0,BC_AUTOMATIC)==-EIO);
    expect("/hooks/hook.txt","portable replica edit");expect("/original/hook.txt","desktop edit");
    propagate_mode=0;assert(!bc_update(&b,0,BC_AUTOMATIC));
    expect("/hooks/hook.txt","converted by reconciler");expect("/original/hook.txt","desktop edit");
    status(&b,BC_CURRENT);bc_close(&b);assert(!bc_open(&b,&fs,"/hooks",0));status(&b,BC_CURRENT);
    b.propagate=propagator;
    put("/hooks/hook.txt","portable again");propagate_mode=3;
    assert(bc_update(&b,0,BC_AUTOMATIC)==-EAGAIN);expect("/original/hook.txt","racing desktop edit");
    expect("/hooks/hook.txt","portable again");status(&b,BC_CONFLICT);
    /* No hook file is left behind by any of these paths. */
    struct fm_meta m;char probe[FM_PATH];
    for(unsigned i=0;i<3;i++){snprintf(probe,sizeof(probe),"/hooks/hook.txt.bc-hook-%u",i);assert(statp(NULL,probe,&m)==-ENOENT);
        snprintf(probe,sizeof(probe),"/original/hook.txt.bc-hook-%u",i);assert(statp(NULL,probe,&m)==-ENOENT);}
    /* Failed or absent notifications never fail the Add. */
    put("/original/plain.txt","plain");b.notify=notifier;notify_mode=1;assert(!bc_add(&b,"/original/plain.txt")&&!b.notify_error);
    put("/original/broken.txt","broken");notify_mode=2;assert(!bc_add(&b,"/original/broken.txt")&&b.notify_error==-EIO);
    expect("/hooks/broken.txt","broken");
    /* A clean replica keeps its bytes; folder members are notified without persistence. */
    put("/original/clean.txt","clean");notify_mode=3;notify_saved=0;assert(!bc_add(&b,"/original/clean.txt"));
    expect("/hooks/clean.txt","replica of design master");expect("/original/clean.txt","clean");assert(notify_saved==1);
    assert(!mk(NULL,"/original/members"));put("/original/members/a.txt","a");put("/original/members/b.txt","b");
    notify_mode=0;notify_calls=0;notify_saved=0;assert(!bc_add(&b,"/original/members"));
    /* Every file of a folder is its own replica pair (catalogue v3). */
    assert(notify_calls==4 && notify_saved==4);
    expect("/hooks/members/a.txt","replica of design master");expect("/original/members/a.txt","design master");
    expect("/hooks/members/b.txt","replica of design master");expect("/original/members/b.txt","design master");
    unsigned folder=b.count-1;struct bc_member_state *states;unsigned nstates;
    assert(!bc_refresh(&b) && b.entries[folder].status==BC_CURRENT);
    assert(!bc_member_states(&b,folder,&states,&nstates) && nstates==2 && states[0].status==BC_CURRENT && states[1].status==BC_CURRENT);free(states);
    bc_close(&b);assert(!bc_open(&b,&fs,"/hooks",0));assert(!bc_refresh(&b) && b.entries[folder].status==BC_CURRENT);
    /* One file changes: only it moves, through its own SingleChangeHook; the
     * other keeps its replica-specific bytes. */
    put("/original/members/a.txt","desktop a");
    assert(!bc_member_states(&b,folder,&states,&nstates) && nstates==2);
    assert(!strcmp(states[0].path,"a.txt") && states[0].status==BC_FROM_ORIGINAL && states[1].status==BC_CURRENT);free(states);
    b.propagate=propagator;propagate_mode=0;int before=propagate_calls;
    assert(!bc_update(&b,folder,BC_AUTOMATIC) && propagate_calls==before+1);
    expect("/hooks/members/a.txt","converted by reconciler");expect("/original/members/a.txt","desktop a");
    expect("/hooks/members/b.txt","replica of design master");expect("/original/members/b.txt","design master");
    assert(!bc_member_states(&b,folder,&states,&nstates) && states[0].status==BC_CURRENT && states[1].status==BC_CURRENT);free(states);
    bc_close(&b);assert(!bc_open(&b,&fs,"/hooks",0));assert(!bc_refresh(&b) && b.entries[folder].status==BC_CURRENT);
    /* Without a hook the changed file is copied; a conflict in one file
     * takes the choice for that file only. */
    put("/hooks/members/b.txt","portable b");assert(!bc_update(&b,folder,BC_AUTOMATIC));expect("/original/members/b.txt","portable b");
    put("/hooks/members/a.txt","laptop a");put("/original/members/a.txt","desktop a2");put("/original/members/b.txt","desktop b");
    assert(!bc_member_states(&b,folder,&states,&nstates) && states[0].status==BC_CONFLICT && states[1].status==BC_FROM_ORIGINAL);free(states);
    assert(bc_update(&b,folder,BC_AUTOMATIC)==-EEXIST);expect("/hooks/members/b.txt","portable b");
    assert(!bc_update(&b,folder,BC_USE_COPY));expect("/original/members/a.txt","laptop a");expect("/hooks/members/b.txt","desktop b");
    bc_close(&b);notify_mode=propagate_mode=0;
}
static int dock_ack_calls;
static int dock_ack(void *ctx,int fd){(void)ctx;char c;dock_ack_calls++;return read(fd,&c,1)==1?0:-EIO;}
static void dock_event(int fd){assert(write(fd,"d",1)==1);}
static int dock_readable(int fd){struct pollfd p={fd,POLLIN,0};return poll(&p,1,0)>0;}
/* WM_DEVICECHANGE / DBT_CONFIGCHANGED: the observer descriptor wakes the
 * loop; undocking refreshes, docking updates arriving originals at once
 * (the 2 s reconnect timer is parked), conflicts wait for the user. */
static void docking_ui(void)
{
    assert(!mk(NULL,"/dock"));put("/original/dock.txt","v1");put("/original/clash.txt","base");
    struct bc_app *a=calloc(1,sizeof(*a));struct du_ui *u=calloc(1,sizeof(*u));uint32_t *px=calloc(BC_W*BC_H,4);assert(a&&u&&px);
    du_init(u,px,BC_W,BC_H);assert(!bc_attach(a,u,&fs));assert(a->dock_fd==-1);
    assert(!bc_app_open(a,"/dock",1));
    event(u,a,DU_EV_DIALOG,BC_D_ADD,0,"/original/dock.txt");event(u,a,DU_EV_DIALOG,BC_D_ADD,0,"/original/clash.txt");
    assert(a->model.count==2);
    int p[2];assert(!pipe(p));a->dock_fd=p[0];a->dock_ack=dock_ack;a->host=a;u->wait_fds[0]=p[0];u->wait_count=1;
    a->poll_at=UINT64_MAX;
    bc_poll(a);assert(!dock_ack_calls && !a->docked); /* no event, timer parked: nothing */
    original_error=-ENODEV;dock_event(p[1]);bc_poll(a);
    assert(dock_ack_calls==1 && !dock_readable(p[0]) && a->docked==1);
    assert(a->model.entries[0].status==BC_UNAVAILABLE && a->model.entries[1].status==BC_UNAVAILABLE);
    expect("/dock/dock.txt","v1");
    put("/original/dock.txt","v2 desktop");put("/original/clash.txt","desktop");put("/dock/clash.txt","portable");
    a->poll_at=UINT64_MAX;original_error=0;dock_event(p[1]);bc_poll(a);
    assert(a->docked==2 && a->dock_updates==1);
    expect("/dock/dock.txt","v2 desktop");assert(a->model.entries[0].status==BC_CURRENT);
    assert(a->model.entries[1].status==BC_CONFLICT);expect("/dock/clash.txt","portable");expect("/original/clash.txt","desktop");
    /* An event during a dialog is consumed at once and handled afterwards. */
    du_message(u,BC_D_INFO,"t","t",DU_DLG_ICON_INFO,NULL,0,0,0);
    a->poll_at=UINT64_MAX;original_error=-ENODEV;dock_event(p[1]);bc_poll(a);
    assert(!dock_readable(p[0]) && a->dock_pending && a->docked==2);
    du_dialog_close(u);bc_poll(a);assert(!a->dock_pending && a->docked==3 && a->model.entries[0].status==BC_UNAVAILABLE);
    put("/original/dock.txt","v3");original_error=0;
    /* Add notification: another process adds to the catalogue (Send To). */
    struct briefcase other={0};put("/original/sent.txt","sent");
    assert(!bc_open(&other,&fs,"/dock",0));assert(!bc_add(&other,"/original/sent.txt"));bc_close(&other);
    a->poll_at=UINT64_MAX;dock_event(p[1]);bc_poll(a);
    assert(a->reloaded==1 && a->model.count==3 && !strcmp(a->model.entries[2].name,"sent.txt"));
    expect("/dock/dock.txt","v3");assert(a->dock_updates==2);
    a->poll_at=0;bc_poll(a);assert(a->reloaded==1); /* unchanged catalogue: no reload */
    /* A broken observer leaves the wait list instead of spinning the loop. */
    close(p[1]);bc_poll(a);assert(a->dock_fd==-1 && u->wait_fds[0]==-1);close(p[0]);
    bc_detach(a);free(a);free(u);free(px);
}
static void ui_test(const char *frames)
{
    assert(!mk(NULL,"/ui")); put("/original/report.txt","first");
    struct bc_app *a=calloc(1,sizeof(*a)); struct du_ui *u=calloc(1,sizeof(*u)); uint32_t *px=calloc(BC_W*BC_H,4); assert(a && u && px);
    du_init(u,px,BC_W,BC_H); assert(!bc_attach(a,u,&fs));
    assert(!bc_app_open(a,"/ui",1)); event(u,a,DU_EV_DIALOG,BC_D_ADD,0,"/original/report.txt"); assert(a->model.count==1);
    du_render(u); at_save(frames,"briefcase-current",u);
    put("/original/report.txt","desktop"); put("/ui/report.txt","portable");
    event(u,a,DU_EV_ACTIVATE,BC_UPDATE_ALL,0,NULL); assert(u->dialog.id==BC_D_INFO); du_dialog_close(u);
    expect("/original/report.txt","desktop"); expect("/ui/report.txt","portable");
    event(u,a,DU_EV_ACTIVATE,BC_UPDATE,0,NULL); assert(u->dialog.id==BC_D_CONFLICT);
    du_render(u); at_save(frames,"briefcase-conflict",u);
    du_dialog_close(u); event(u,a,DU_EV_DIALOG,BC_D_CONFLICT,2,NULL); expect("/ui/report.txt","portable");
    a->pump=cancel_pump;a->host=a;
    event(u,a,DU_EV_ACTIVATE,BC_UPDATE,0,NULL);
    assert(!a->busy && a->cancel && a->model.count==1 && u->dialog.id==BC_D_INFO);
    expect("/ui/report.txt","portable");expect("/original/report.txt","desktop");
    a->pump=NULL;du_dialog_close(u);
    event(u,a,DU_EV_ACTIVATE,BC_UPDATE,0,NULL); du_dialog_close(u); event(u,a,DU_EV_DIALOG,BC_D_CONFLICT,0,NULL);
    expect("/ui/report.txt","desktop"); assert(a->model.entries[0].status==BC_CURRENT);
    event(u,a,DU_EV_ACTIVATE,BC_SPLIT,0,NULL); assert(u->dialog.id==BC_D_SPLIT); du_dialog_close(u);
    event(u,a,DU_EV_DIALOG,BC_D_SPLIT,0,NULL); assert(!a->model.count); expect("/ui/report.txt","desktop");
    /* fx-bigfolders round 2: Add File and Add Folder take the host's stream of a folder (du_lister_each): 5,000
     * entries from one call, the first rows at once and the rest in the toolkit's next turns. */
    a->list_each=many_each;
    event(u,a,DU_EV_ACTIVATE,BC_ADD,0,NULL);
    assert(u->dialog.kind==DU_DLG_OPEN && u->dialog.id==BC_D_ADD && many_calls==1 && u->dialog.entry_count>=2048);
    for (unsigned i=0;i<200 && u->dialog.entry_count<MANY;i++) du_tick(u,u->now+1000000);
    assert(u->dialog.entry_count==MANY && many_calls==1 && !strcmp(u->dialog.entries[MANY-1].name,"scan4999.tif"));
    du_dialog_close_all(u);
    event(u,a,DU_EV_ACTIVATE,BC_ADD_FOLDER,0,NULL);
    assert(u->dialog.kind==DU_DLG_FOLDER && u->dialog.id==BC_D_ADD_FOLDER && many_calls>1);
    du_dialog_close_all(u); a->list_each=NULL;
    bc_detach(a); free(a); free(u); free(px);
}
/* fx-bigfolders round 2: a folder above the 4,096 names per directory and members per folder that the Briefcase
 * stopped at: added, synchronised in both directions, kept by the catalogue across a reopening. */
static void big_folder(void)
{
    enum { N=4200 };
    struct briefcase b={0}; char path[64];
    assert(!mk(NULL,"/big")); assert(!mk(NULL,"/original/camera"));
    for (unsigned i=0;i<N;i++) { snprintf(path,sizeof(path),"/original/camera/img%04u.txt",i); put(path,"v1"); }
    sync_skip=1;
    assert(!bc_open(&b,&fs,"/big",1)); assert(!bc_add(&b,"/original/camera"));
    assert(b.count==1 && b.entries[0].tree && b.entries[0].member_count==N);
    assert(!strcmp(b.entries[0].members[0].path,"img0000.txt") && !strcmp(b.entries[0].members[N-1].path,"img4199.txt"));
    expect("/big/camera/img0000.txt","v1"); expect("/big/camera/img4199.txt","v1");
    put("/original/camera/img4150.txt","edited original"); put("/big/camera/img4100.txt","edited copy");
    assert(!bc_update(&b,0,BC_AUTOMATIC));
    expect("/big/camera/img4150.txt","edited original"); expect("/original/camera/img4100.txt","edited copy");
    bc_close(&b); assert(!bc_open(&b,&fs,"/big",0));
    assert(b.count==1 && b.entries[0].member_count==N); status(&b,BC_CURRENT);
    struct bc_member_state *states=NULL; unsigned count=0;
    assert(!bc_member_states(&b,0,&states,&count) && count==N && states[N-1].status==BC_CURRENT); free(states);
    bc_close(&b); sync_skip=0;
    puts("PASS fx-bigfolders briefcase: a folder of 4,200 files added, updated in both directions and reopened with every member");
}
int main(int argc,char **argv)
{
    assert(argc==3); root=argv[1]; native=fm_native_backup_vfs();
    assert(!mk(NULL,"/original")); assert(!mk(NULL,"/case")); model(); application_reconciliation(); directories_and_recovery(); legacy_catalogue(); explorer_shares_model(); replica_hooks(); docking_ui(); ui_test(argv[2]); big_folder();
    puts("briefcase: PASS (bidirectional updates, conflicts, faults, persistence, replica notifications, SingleChangeHook, docking events, toolkit)"); fflush(stdout); return 0;
}
