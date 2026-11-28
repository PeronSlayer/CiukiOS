/* SPDX-License-Identifier: MIT -- real controller/worker retry, with faults at
 * individual VFS boundaries. Completed siblings and partial bytes must survive. */
#include <stdatomic.h>
#include "../../../apps/files/transfer.h"

enum retry_point { RETRY_NONE, RETRY_OPEN, RETRY_WRITE, RETRY_SYNC, RETRY_PUBLISH,
                   RETRY_LIST, RETRY_DELETE, RETRY_MKDIR, RETRY_STAT, RETRY_RMDIR, RETRY_READ, RETRY_MOVE };
static atomic_int retry_point, retry_error, retry_calls;
static int retry_fd=-1, retry_partial;
static struct fm_vfs retry_fs;
static int refuse_io(enum retry_point point)
{
    int error=atomic_load(&retry_error);
    if (!error || atomic_load(&retry_point)!=(int)point) return 0;
    atomic_fetch_add(&retry_calls,1);
    return -error;
}
static int retry_open(void *ctx,const char *path,int create)
{
    int copy=create && strstr(path,".ciuki-copy-");
    int r=copy ? refuse_io(RETRY_OPEN) : 0;
    if (r) return r;
    int fd=fake_vfs.open(ctx,path,create);
    if (copy && fd>=0) retry_fd=fd;
    return fd;
}
static int retry_write(void *ctx,int fd,const void *data,unsigned count)
{
    if (fd==retry_fd && atomic_load(&retry_point)==RETRY_WRITE) {
        if (retry_partial && count>7) { retry_partial=0; return fake_vfs.write(ctx,fd,data,7); }
        int r=refuse_io(RETRY_WRITE); if (r) return r;
    }
    return fake_vfs.write(ctx,fd,data,count);
}
static int retry_read(void *ctx,int fd,void *data,unsigned count)
{
    int r=refuse_io(RETRY_READ); return r ? r : fake_vfs.read(ctx,fd,data,count);
}
static int retry_sync(void *ctx,int fd)
{ int r=fd==retry_fd ? refuse_io(RETRY_SYNC) : 0; return r ? r : fake_vfs.sync(ctx,fd); }
static int retry_rename(void *ctx,const char *from,const char *to)
{
    int r=strstr(from,".ciuki-copy-") ? refuse_io(RETRY_PUBLISH) :
        !strcmp(from,"/Documents/Source/b.txt") ? refuse_io(RETRY_MOVE) : 0;
    return r ? r : fake_vfs.rename(ctx,from,to);
}
static int retry_unlink(void *ctx,const char *path)
{
    int r=!strcmp(path,"/Documents/Source/b.txt") ? refuse_io(RETRY_DELETE) : 0;
    return r ? r : fake_vfs.unlink(ctx,path);
}
static int retry_mkdir(void *ctx,const char *path)
{ int r=refuse_io(RETRY_MKDIR); return r ? r : fake_vfs.mkdir(ctx,path); }
static int retry_stat(void *ctx,const char *path,struct fm_meta *meta)
{ int r=refuse_io(RETRY_STAT); return r ? r : fake_vfs.stat_path(ctx,path,meta); }
static int retry_rmdir(void *ctx,const char *path)
{ int r=refuse_io(RETRY_RMDIR); return r ? r : fake_vfs.rmdir(ctx,path); }
static int retry_list(void *ctx,const char *path,unsigned flags,fm_emit emit,void *arg)
{
    int r=refuse_io(RETRY_LIST);
    if (r) {
        /* A real enumeration may emit entries before failing. Its partial
         * allocation must be discarded before the retry emits them again. */
        struct fm_meta meta={.type=FM_FILE,.size=19};
        int emitted=emit("partial.txt",&meta,arg);
        return emitted ? emitted : r;
    }
    return fake_vfs.list(ctx,path,flags,emit,arg);
}
static void retry_fixture(enum retry_point point,int error)
{
    fake_image_tree(); fake_create("/Documents/Source",FM_DIR); fake_create("/Documents/Dest",FM_DIR);
    fake_file("/Documents/Source/a.txt",19,3); fake_file("/Documents/Source/b.txt",31,7);
    retry_fs=fake_vfs; retry_fs.open=retry_open; retry_fs.write=retry_write;
    retry_fs.sync=retry_sync; retry_fs.rename=retry_rename; retry_fs.unlink=retry_unlink;
    retry_fs.mkdir=retry_mkdir; retry_fs.stat_path=retry_stat; retry_fs.list=retry_list;
    retry_fs.rmdir=retry_rmdir; retry_fs.read=retry_read;
    retry_fd=-1; retry_partial=1;
    atomic_store(&retry_point,point); atomic_store(&retry_calls,0); atomic_store(&retry_error,error);
}
static int model_retry_answer(void *ctx,int error)
{
    unsigned *answers=ctx; (*answers)++;
    assert(error==-atomic_load(&retry_error));
    atomic_store(&retry_error,0); return 1;
}
static void retry_model_tests(void)
{
    for (enum retry_point point=RETRY_OPEN;point<=RETRY_READ;point++) {
        retry_fixture(point,point==RETRY_WRITE ? ENOSPC : point==RETRY_OPEN ? EROFS : EBUSY);
        struct fm_job *j=calloc(1,sizeof(*j)); assert(j);
        char *paths[]={"/Documents/Source"};
        enum fm_job_kind kind=point==RETRY_DELETE || point==RETRY_RMDIR ? FM_DELETE : FM_COPY;
        assert(!fm_job_start(j,&retry_fs,kind,paths,1,kind==FM_COPY ? "/Documents/Dest" : NULL));
        unsigned answers=0; j->retry_io=model_retry_answer; j->retry_ctx=&answers;
        for (unsigned turn=0;j->state==FM_RUNNING;turn++) { assert(turn<300); fm_job_step(j); }
        assert(j->state==FM_DONE && answers==1 && atomic_load(&retry_calls)==1);
        assert(j->completed==1 && j->total_items==3 && j->items_done==3);
        if (kind==FM_DELETE) assert(fake_lookup("/Documents/Source")<0);
        else {
            assert(j->bytes==50 && j->total_bytes==50 && j->files==2 && j->folders==1);
            for (unsigned file=0;file<2;file++) {
                char src[128],dest[128]; snprintf(src,sizeof(src),"/Documents/Source/%c.txt",'a'+file);
                snprintf(dest,sizeof(dest),"/Documents/Dest/Source/%c.txt",'a'+file);
                int s=fake_lookup(src),d=fake_lookup(dest); assert(s>=0 && d>=0);
                assert(fake_nodes[s].meta.size==fake_nodes[d].meta.size && !memcmp(fake_nodes[s].data,fake_nodes[d].data,(size_t)fake_nodes[s].meta.size));
            }
            assert(fake_lookup("/Documents/Dest/Source/partial.txt")<0);
        }
        fm_job_destroy(j); free(j); fake_assert_clean();
    }
    /* A completed move has removed its source. Replaying the selection
     * would fail or act on a different object, so keep the current frame. */
    for (int cross_volume=0;cross_volume<2;cross_volume++) {
        retry_fixture(cross_volume ? RETRY_WRITE : RETRY_MOVE,EBUSY);
        struct fm_job *j=calloc(1,sizeof(*j)); assert(j);
        char *paths[]={"/Documents/Source/a.txt","/Documents/Source/b.txt"};
        const char *dest=cross_volume ? "/mnt/d" : "/Documents/Dest";
        fake_create("/mnt",FM_DIR); fake_create("/mnt/d",FM_DIR);
        assert(!fm_job_start(j,&retry_fs,FM_MOVE,paths,2,dest));
        unsigned answers=0; j->retry_io=model_retry_answer; j->retry_ctx=&answers;
        for (unsigned turn=0;j->state==FM_RUNNING;turn++) { assert(turn<300); fm_job_step(j); }
        assert(j->state==FM_DONE && answers==1 && j->completed==2 && j->bytes==50);
        assert(fake_lookup(paths[0])<0 && fake_lookup(paths[1])<0);
        char a[128],b[128]; snprintf(a,sizeof(a),"%s/a.txt",dest); snprintf(b,sizeof(b),"%s/b.txt",dest);
        assert(fake_lookup(a)>=0 && fake_lookup(b)>=0);
        fm_job_destroy(j); free(j); fake_assert_clean();
    }
    puts("PASS fx-explorer2 exact-I/O retry: open/read/short write/sync/publish/stat/mkdir/partial enumeration/delete/rmdir, recursive totals, same/cross-volume moves and completed siblings");
}
static void retry_tick(void)
{
    struct du_event tick={.type=DU_EV_TICK,.id=1}; files_event(&ui,&tick,&app);
    struct timespec pause={.tv_nsec=1000000}; nanosleep(&pause,NULL);
}
static void retry_wait(int dialog)
{
    for (unsigned n=0;dialog ? du_dialog_id(&ui)!=dialog : app.job_active;n++) {
        if (n==5000) {
            pthread_mutex_lock(&app.transfer->lock);
            fprintf(stderr,"retry wait: want=%d actual=%d active=%d retry=%d publication=%u/%u calls=%d\n",dialog,du_dialog_id(&ui),app.job_active,
                app.transfer->view.retry_error,app.transfer->publication,app.job_publication,atomic_load(&retry_calls));
            pthread_mutex_unlock(&app.transfer->lock);
        }
        assert(n<5000); retry_tick();
    }
    settle();
}
static void retry_ui_start(void)
{
    memset(&app,0,sizeof(app)); du_init(&ui,pixels,760,520);
    assert(!files_setup(&app,&ui,&retry_fs,"/Documents/Source"));
    int a=find("a.txt"),b=find("b.txt"); assert(a>=0 && b>=0);
    fm_select(&app.model,(unsigned)a,0); fm_select(&app.model,(unsigned)b,DU_CTRL);
    /* The clipboard is prepared through the real command; faults only apply
     * to the transfer's .ciuki-copy descriptor, never to profile writes. */
    activate(COPY); assert(!files_navigate(&app,"/Documents/Dest")); activate(PASTE);
}
static void retry_ui_tests(void)
{
    const int errors[]={ENOSPC,EROFS,EBUSY,EACCES,EPERM};
    for (unsigned k=0;k<sizeof(errors)/sizeof(*errors);k++) {
        retry_fixture(RETRY_WRITE,errors[k]); retry_ui_start(); retry_wait(260);
        assert(app.job_active && ui.dialog.buttons==2 && atomic_load(&retry_calls)==1);
        assert(strstr(ui.dialog.text,"a.txt"));
        /* fx-nestdlg: the error box is owned by the progress window, kept below it. */
        assert(du_dialog_depth(&ui)==1 && du_dialog_level(&ui,0)->id==205 && du_dialog_level(&ui,0)->kind==DU_DLG_PROGRESS);
        int italian=getenv("LC_ALL") && !strncmp(getenv("LC_ALL"),"it",2);
        assert(strstr(ui.dialog.items[0].text,italian ? "Riprova" : "Retry"));
        assert(strstr(ui.dialog.items[1].text,italian ? "Annulla" : "Cancel"));
        unsigned attempts=(unsigned)atomic_load(&retry_calls);
        for (unsigned turn=0;turn<20;turn++) retry_tick();
        assert((unsigned)atomic_load(&retry_calls)==attempts); /* sleeps until input */
        assert(!pthread_mutex_trylock(&app.transfer->lock)); pthread_mutex_unlock(&app.transfer->lock);
        char name[64]; snprintf(name,sizeof(name),"explorer2-retry-%d",errors[k]); parity_dialog_frame(name);
        unsigned progress_serial=du_dialog_level(&ui,0)->serial;
        atomic_store(&retry_error,0); dialog_pick(0);
        assert(!du_dialog_depth(&ui) && (!ui.dialog.kind || ui.dialog.serial==progress_serial));   /* the same progress window again */
        retry_wait(0);
        assert(app.job.state==FM_DONE && app.job.bytes==50 && app.job.completed==2);
        assert(fake_lookup("/Documents/Dest/a.txt")>=0 && fake_lookup("/Documents/Dest/b.txt")>=0);
        files_destroy(&app); fake_assert_clean();
    }
    /* Esc cancels a paused write; its seven-byte temporary disappears and
     * neither source is removed. A later independent copy still works. */
    retry_fixture(RETRY_WRITE,ENOSPC); retry_ui_start(); retry_wait(260);
    key(DU_KEY_ESC); retry_wait(0);
    assert(app.job.state==FM_CANCELLED && !app.job.error && !app.job.cleanup_error);
    assert(fake_lookup("/Documents/Dest/a.txt")<0 && fake_lookup("/Documents/Source/a.txt")>=0);
    atomic_store(&retry_error,0); activate(PASTE); retry_wait(0); assert(app.job.state==FM_DONE);
    files_destroy(&app); fake_assert_clean();
    /* cx5.replace_cancel: raw Escape at Confirm File Replace, before any
     * replacement is accepted. Existing destination and both sources survive;
     * no copy temporary, partial publication or owner Undo is a success. */
    retry_fixture(RETRY_WRITE,0); fake_file("/Documents/Dest/a.txt",5,99);
    retry_ui_start(); retry_wait(201);
    key(DU_KEY_ESC); retry_wait(0);
    int unchanged=fake_lookup("/Documents/Dest/a.txt");
    assert(app.job.state==FM_CANCELLED && !app.job.error && !app.job.cleanup_error && unchanged>=0);
    assert(fake_nodes[unchanged].meta.size==5 && fake_nodes[unchanged].data[0]==99);
    assert(fake_lookup("/Documents/Source/a.txt")>=0 && fake_lookup("/Documents/Source/b.txt")>=0);
    assert(fake_lookup("/Documents/Dest/b.txt")<0);
    files_destroy(&app); fake_assert_clean();
    puts("PASS cx5 Confirm File Replace Escape: existing bytes and both sources retained, no sibling publication, clean worker");
    retry_fixture(RETRY_WRITE,ENOSPC); fake_file("/Documents/Dest/a.txt",5,99);
    retry_ui_start(); retry_wait(201);
    assert(du_dialog_depth(&ui)==1 && du_dialog_level(&ui,0)->id==205);   /* fx-nestdlg: Confirm File Replace owned by the progress window */
    dialog_pick(0); retry_wait(260);
    key(DU_KEY_ESC); retry_wait(0);
    int old=fake_lookup("/Documents/Dest/a.txt");
    assert(app.job.state==FM_CANCELLED && old>=0 && fake_nodes[old].meta.size==5 && fake_nodes[old].data[0]==99);
    files_destroy(&app); fake_assert_clean();
    /* Destruction must wake the sleeping worker, cancel, clean its temporary
     * and join it without asking for a response from a disappearing UI. */
    retry_fixture(RETRY_WRITE,ENOSPC); retry_ui_start(); retry_wait(260);
    files_destroy(&app); fake_assert_clean(); assert(fake_lookup("/Documents/Dest/a.txt")<0);
    puts("PASS fx-explorer2 Retry/Cancel UI: all five recoverable errors, sleeping mailbox, partial bytes, raw Esc, existing destination, cleanup, next job and destruction");
}
/* fx-inuse: a refused same-volume move records its errno and the kernel's
 * holder answer (struct fm_vfs holder) in the job log, and a user Cancel
 * after the refusal no longer reports "errors=0". */
static unsigned holder_calls;
static int retry_holder(void *ctx,const char *path,char out[FM_HOLDER_TEXT])
{
    (void)ctx; holder_calls++; assert(!strcmp(path,"/Documents/Source/b.txt"));
    snprintf(out,FM_HOLDER_TEXT,"24/files/open owner=native object=b.txt"); return 0;
}
static void retry_busy_log_test(void)
{
    const char *dir=getenv("TMPDIR"); char path[512];
    snprintf(path,sizeof(path),"%s/ciuki-inuse-log-XXXXXX",dir && dir[0] ? dir : "/tmp");
    int fd=mkstemp(path); assert(fd>=0);
    fflush(stderr); int saved=dup(2); assert(saved>=0 && dup2(fd,2)>=0);
    retry_fixture(RETRY_MOVE,EBUSY); retry_fs.holder=retry_holder; holder_calls=0;
    memset(&app,0,sizeof(app)); du_init(&ui,pixels,760,520);
    assert(!files_setup(&app,&ui,&retry_fs,"/Documents/Source"));
    int b=find("b.txt"); assert(b>=0); fm_select(&app.model,(unsigned)b,0);
    activate(CUT); assert(!files_navigate(&app,"/Documents/Dest")); activate(PASTE);
    retry_wait(260); assert(atomic_load(&retry_calls)==1);
    key(DU_KEY_ESC); retry_wait(0);
    assert(app.job.state==FM_CANCELLED && fake_lookup("/Documents/Source/b.txt")>=0 && holder_calls==1);
    files_destroy(&app); fake_assert_clean();
    fflush(stderr); assert(dup2(saved,2)>=0); close(saved);
    char text[4096]; ssize_t n=pread(fd,text,sizeof(text)-1,0); assert(n>0); text[n]=0; close(fd); unlink(path);
    if (!strstr(text,"[files] job=move error=16 busy holder=24/files/open owner=native object=b.txt item=/Documents/Source/b.txt") ||
        !strstr(text,"[files] job=move cancel") || !strstr(text,"errors=1 error=16")) { fprintf(stderr,"log: %s\n",text); assert(0); }
    puts("PASS fx-inuse Files job log: a refused move names errno 16 and the holder, Cancel keeps errors=1 error=16");
}
static void second_pass_navigation(void)
{
    char *saved_home=getenv("HOME") ? strdup(getenv("HOME")) : NULL;
    char *saved_profile=getenv("CIUKI_PROFILE") ? strdup(getenv("CIUKI_PROFILE")) : NULL;
    char *saved_root=getenv("USERPROFILE") ? strdup(getenv("USERPROFILE")) : NULL;
    assert(!unsetenv("USERPROFILE"));
    assert(!setenv("HOME","/Users/Alice",1) && !setenv("CIUKI_PROFILE","Alice",1));
    fake_image_tree(); fake_create("/Users",FM_DIR); fake_create("/Users/Alice",FM_DIR);
    start("/Documents");
    int home=item_index(ui.menus[3].items,ui.menus[3].count,910); assert(home>=0);
    assert(ui.menus[3].items[home].key==DU_KEY_HOME && ui.menus[3].items[home].modifiers==DU_ALT);
    du_focus(&ui,LIST); chord(DU_KEY_LALT,DU_KEY_HOME); assert(!strcmp(app.model.path,"/Users/Alice"));
    chord(DU_KEY_LALT,DU_KEY_LEFT); assert(!strcmp(app.model.path,"/Documents"));
    activate(910); assert(!strcmp(app.model.path,"/Users/Alice"));
    key(FM_FIND_KEY); assert(app.find_window && app.find_form && !du_dialog_id(&ui));
    files_destroy(&app); fake_assert_clean();
    /* HOME is Documents on native profiles. Both Go Home routes must open
     * the committed profile root, including the supported legacy layout. */
    const char *roots[]={"/CiukiOS/Users/Alice","/Windows/Profiles/Alice"};
    for (unsigned i=0;i<sizeof(roots)/sizeof(*roots);i++) {
        char documents[FM_PATH]; snprintf(documents,sizeof(documents),"%s/Documents",roots[i]);
        assert(!setenv("USERPROFILE",roots[i],1) && !setenv("HOME",documents,1));
        fake_image_tree();
        if (!i) { fake_create("/CiukiOS",FM_DIR); fake_create("/CiukiOS/Users",FM_DIR); }
        else { fake_create("/Windows",FM_DIR); fake_create("/Windows/Profiles",FM_DIR); }
        fake_create(roots[i],FM_DIR); fake_create(documents,FM_DIR);
        start(documents); du_focus(&ui,LIST);
        chord(DU_KEY_LALT,DU_KEY_HOME); assert(!strcmp(app.model.path,roots[i]));
        chord(DU_KEY_LALT,DU_KEY_LEFT); assert(!strcmp(app.model.path,documents));
        activate(910); assert(!strcmp(app.model.path,roots[i]));
        files_destroy(&app); fake_assert_clean();
    }
    if (saved_home) { assert(!setenv("HOME",saved_home,1)); free(saved_home); } else unsetenv("HOME");
    if (saved_profile) { assert(!setenv("CIUKI_PROFILE",saved_profile,1)); free(saved_profile); } else unsetenv("CIUKI_PROFILE");
    if (saved_root) { assert(!setenv("USERPROFILE",saved_root,1)); free(saved_root); } else unsetenv("USERPROFILE");
    puts("PASS fx-explorer2 Go Home: menu and Alt+Home use the native/legacy profile root with profile-less fallback, Back preserves history; F3 remains Find");
}
static void second_pass_tests(void)
{ retry_model_tests(); retry_ui_tests(); retry_busy_log_test(); second_pass_navigation(); }
