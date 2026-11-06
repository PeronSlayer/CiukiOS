/* SPDX-License-Identifier: MIT */
#include <unistd.h>
#include <fcntl.h>
#include "../../../apps/accessories/briefcase.h"
#include "../../../apps/files/backup.h"
#include "../../../src/kernel/include/ciuki/sha256.h"
#include "acc_test.h"
#include <errno.h>
#include <sys/stat.h>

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
static int syn(void *c,int fd) { (void)c; if (sync_fail || (catalog_fail && fd==cat_fd)) { sync_fail=catalog_fail=0; return -EIO; } return native->sync(NULL,fd); }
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
    bc_detach(a); free(a); free(u); free(px);
}
int main(int argc,char **argv)
{
    assert(argc==3); root=argv[1]; native=fm_native_backup_vfs();
    assert(!mk(NULL,"/original")); assert(!mk(NULL,"/case")); model(); application_reconciliation(); directories_and_recovery(); ui_test(argv[2]);
    puts("briefcase: PASS (bidirectional updates, conflicts, faults, persistence, toolkit)"); fflush(stdout); return 0;
}
