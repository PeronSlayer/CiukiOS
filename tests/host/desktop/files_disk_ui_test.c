/* SPDX-License-Identifier: MIT */
#include "disk_ui_scenario.h"
static int entered,released,closed,declined;
static int slow_list(void *ctx,const char *path,unsigned flags,fm_emit emit,void *arg)
{
    (void)ctx;
    if (!strcmp(path,"/tmp")) {
        __atomic_store_n(&entered,1,__ATOMIC_RELEASE);
        while (!__atomic_load_n(&released,__ATOMIC_ACQUIRE)) { struct timespec t={.tv_sec=0,.tv_nsec=1000000}; nanosleep(&t,NULL); }
    }
    return fake_vfs.list(fake_vfs.ctx,path,flags,emit,arg);
}
static int slow_format(int write,struct ciuki_media_format *r)
{
    if (write) {
        __atomic_store_n(&entered,1,__ATOMIC_RELEASE);
        while (!__atomic_load_n(&released,__ATOMIC_ACQUIRE)) { struct timespec t={.tv_sec=0,.tv_nsec=1000000}; nanosleep(&t,NULL); }
    }
    return disk_test_format(write,r);
}
static void did_close(struct files_app *a) { (void)a; closed++; }
static void did_decline(struct files_app *a) { (void)a; declined++; }
static int delayed_media(struct ciuki_media_state *state)
{
    (void)state;
    __atomic_store_n(&entered,1,__ATOMIC_RELEASE);
    while (!__atomic_load_n(&released,__ATOMIC_ACQUIRE)) { struct timespec t={.tv_sec=0,.tv_nsec=1000000}; nanosleep(&t,NULL); }
    return 0;
}
static void wait_entered(void)
{
    for (unsigned k=0;k<10000 && !__atomic_load_n(&entered,__ATOMIC_ACQUIRE);k++) {
        struct timespec t={.tv_sec=0,.tv_nsec=1000000}; nanosleep(&t,NULL);
    }
    assert(__atomic_load_n(&entered,__ATOMIC_ACQUIRE));
}
static void lifetimes(void)
{
    fake_image_tree(); fake_create("/mnt/e",FM_DIR);
    fake_file("/mnt/e/ordinary.txt",1,9);
    int old=fake_file("/tmp/lifetime.tmp",100,7); fake_nodes[old].meta.modified=(int64_t)time(NULL)-8*86400;
    disk_test_app=calloc(1,sizeof(*disk_test_app)); disk_test_ui=calloc(1,sizeof(*disk_test_ui));
    uint32_t *pixels=calloc(560*400,4); assert(disk_test_app && disk_test_ui && pixels);
    struct files_app *a=disk_test_app; struct du_ui *u=disk_test_ui;
    du_init(u,pixels,560,400); a->close=did_close; a->close_declined=did_decline;
    a->media_format=slow_format; a->media.type[4]=CIUKI_MEDIA_USB; a->media.generation[4]=17;
    struct fm_vfs slow=fake_vfs; slow.list=slow_list; a->cleanup_fs=&slow;
    assert(!files_setup(a,u,&fake_vfs,"/Documents")); disk_test_settle();
    /* Native Files delegates warning ownership across its windows, but the
     * same queued entry route still starts Cleanup after initial navigation. */
    a->global_resource_warnings=1; a->media_space=disk_test_space;
    disk_test_full=disk_test_counting=0;
    fake_file("/broker-source.txt",12,31);
    assert(!files_navigate(a,"/")); disk_test_settle();
    assert(fm_select_name(&a->model,"broker-source.txt",0)>=0);
    files_event(u,&(struct du_event){.type=DU_EV_ACTIVATE,.id=5},a);
    assert(!files_navigate(a,"/Documents")); disk_test_settle();
    files_event(u,&(struct du_event){.type=DU_EV_ACTIVATE,.id=6},a); disk_test_settle();
    assert(!du_dialog_id(u) && !a->disk_pending && !files_disk_busy(a));
    assert(fake_lookup("/Documents/broker-source.txt")>=0);
    entered=0; released=1;
    a->disk_drive=2; a->disk_pending=1; disk_test_settle();
    assert(du_dialog_id(u)==213); disk_test_press(DU_KEY_ESC);
    a->global_resource_warnings=0; a->media_space=NULL;
    entered=released=0; a->media_read=delayed_media;
    files_event(u,&(struct du_event){.type=DU_EV_TICK,.id=2},a); wait_entered();
    assert(a->reading && !a->loading);
    assert(!files_disk_open(a,2,0) && !files_disk_busy(a) && a->disk_pending);
    __atomic_store_n(&released,1,__ATOMIC_RELEASE); disk_test_settle();
    assert(du_dialog_id(u)==213); disk_test_press(DU_KEY_ESC); a->media_read=NULL;
    entered=released=0;
    assert(!files_disk_open(a,2,0)); wait_entered();
    disk_test_press(DU_KEY_ESC); assert(files_disk_busy(a));
    __atomic_store_n(&released,1,__ATOMIC_RELEASE); disk_test_settle();
    assert(!du_dialog_id(u) && fake_lookup("/tmp/lifetime.tmp")>=0);
    entered=released=0;
    assert(!files_disk_open(a,2,0)); wait_entered();
    assert(!files_close_request(a) && !closed);
    __atomic_store_n(&released,1,__ATOMIC_RELEASE); disk_test_settle();
    assert(closed==1 && fake_lookup("/tmp/lifetime.tmp")>=0); a->close_pending=0; du_dialog_close(u);
    assert(!files_disk_open(a,4,1)); disk_test_settle(); du_set_text(&u->dialog.items[8],"GAMES");
    entered=released=0; disk_test_accept(0); disk_test_accept(0); wait_entered();
    assert(!files_close_request(a) && declined==1 && !a->close_pending);
    disk_test_press(DU_KEY_ESC); assert(files_disk_busy(a) && du_dialog_id(u)==215);
    __atomic_store_n(&released,1,__ATOMIC_RELEASE); disk_test_settle();
    assert(du_dialog_id(u)==219 && closed==1);
    disk_test_press(DU_KEY_ESC);
    assert(!files_navigate(a,"/mnt/e")); disk_test_settle();
    assert(fm_select_name(&a->model,"ordinary.txt",0)>=0);
    files_event(u,&(struct du_event){.type=DU_EV_CONTEXT,.id=107,.index=(int)a->model.active,.x=200,.y=160},a);
    for (unsigned i=0;i<a->popup_count;i++) assert(a->popup[i].id!=313 && a->popup[i].id!=312);
    disk_test_press(DU_KEY_ESC);
    files_destroy(a); du_dialog_close(u); fake_assert_clean(); free(pixels); free(a); free(u);
    disk_test_app=NULL; disk_test_ui=NULL;
}
static void review_frame(struct du_ui *u,const char *label,void *ctx)
{
    char name[100],path[1200]; snprintf(name,sizeof(name),"%s",label);
    for (unsigned i=0;name[i];i++) if (name[i]==' ') name[i]='-';
    snprintf(path,sizeof(path),"%s/g29-%s.xrgb",(const char *)ctx,name);
    FILE *f=fopen(path,"wb"); assert(f);
    assert(fwrite(u->canvas.pixels,4,(size_t)u->canvas.width*u->canvas.height,f)==(size_t)u->canvas.width*u->canvas.height); fclose(f);
    snprintf(path,sizeof(path),"%s/g29-%s.size",(const char *)ctx,name);
    f=fopen(path,"w"); assert(f); fprintf(f,"%d %d",u->canvas.width,u->canvas.height); fclose(f);
}
static int cooperative_format(int write,struct ciuki_media_format *r)
{
    if (!write) return disk_test_format(0,r);
    __atomic_store_n(&entered,1,__ATOMIC_RELEASE);
    while (!__atomic_load_n(&released,__ATOMIC_ACQUIRE)) { struct timespec t={.tv_nsec=1000000}; nanosleep(&t,NULL); }
    return -ECANCELED;
}
static int cooperative_status(int cancel,struct ciuki_media_format_status *r)
{
    assert(pthread_equal(pthread_self(),disk_test_main));
    assert(r->drive==4 && r->generation==17 && r->size==sizeof(*r));
    r->state=cancel ? CIUKI_FORMAT_CANCEL_REQUESTED : CIUKI_FORMAT_RUNNING;
    r->phase=CIUKI_FORMAT_PHASE_SCAN; r->completed=1024; r->total=4096;
    if (cancel) __atomic_store_n(&released,1,__ATOMIC_RELEASE);
    return 0;
}
static void format_progress_tests(const char *frames)
{
    for (int close=0;close<2;close++) {
        fake_image_tree(); fake_create("/mnt/e",FM_DIR);
        disk_test_app=calloc(1,sizeof(*disk_test_app)); disk_test_ui=calloc(1,sizeof(*disk_test_ui));
        uint32_t *pixels=calloc(560*400,4); assert(disk_test_app && disk_test_ui && pixels);
        struct files_app *a=disk_test_app; struct du_ui *u=disk_test_ui;
        du_init(u,pixels,560,400); a->close=did_close; a->close_declined=did_decline;
        a->media_format=cooperative_format; a->media_format_status=cooperative_status;
        a->media.type[4]=CIUKI_MEDIA_USB; a->media.generation[4]=17;
        assert(!files_setup(a,u,&fake_vfs,"/Documents")); disk_test_settle();
        assert(!files_disk_open(a,4,1)); disk_test_settle();
        du_set_text(&u->dialog.items[8],"GAMES"); entered=released=0;
        a->format_result=FM_FORMAT_DONE;   /* not the outcome of a cancelled run */
        disk_test_accept(0); disk_test_accept(0); wait_entered();
        u->service(u,a);
        assert(du_dialog_id(u)==215 && !u->dialog.items[0].disabled && u->dialog.progress==250 && u->dialog.progress_total==1000);
        assert(strstr(u->dialog.text,"Checking disk surface") && strstr(u->dialog.text,"1024 of 4096 sectors"));
        if (!close) disk_test_frame(frames ? review_frame : NULL,"format sector progress",(void *)frames);
        int before=closed,declines=declined;
        if (close) assert(!files_close_request(a) && a->close_pending && declined==declines);
        else disk_test_press(DU_KEY_ESC);
        disk_test_settle();
        if (close) assert(closed==before+1);
        else {
            assert(du_dialog_id(u)==219 && strstr(u->dialog.text,"Format canceled") && !strstr(u->dialog.text,"Format complete"));
            assert(a->format_result==FM_FORMAT_CANCEL);   /* fx-win16beta round 3: a cancelled run is SHFMT_CANCEL */
            disk_test_frame(frames ? review_frame : NULL,"format cancelled",(void *)frames);
        }
        files_destroy(a); du_release(u); free(pixels); free(a); free(u); fake_assert_clean();
        disk_test_app=NULL; disk_test_ui=NULL;
    }
    puts("PASS fx-bc fm2 Format UI: sector progress, Cancel and close wait for cooperative worker completion, cancelled summary");
}
/* fx-win16beta round 3: --format=X: (SHELL.400 SHFormatDrive, disk_tools.h). The request opens its drive's Format
 * dialog once the window is idle, presets it from SHFormatDrive's options and records the outcome the process exits
 * with: a completed format, a cancelled one, a drive that cannot be formatted, or an error. */
static int shell_format_mode;   /* 1: the format itself fails, 2: no file system fits the disk */
static int shell_format(int write,struct ciuki_media_format *r)
{
    if (r->drive==0) {   /* a 1.44 MB diskette, only offered */
        assert(!write && !pthread_equal(pthread_self(),disk_test_main));
        r->filesystem=12; r->sectors=r->total_sectors=2880; r->cluster_bytes=512; r->supported_filesystems=CIUKI_FORMAT_FAT12;
        return 0;
    }
    if (write && shell_format_mode==1) { assert(!pthread_equal(pthread_self(),disk_test_main)); return -EIO; }
    int e=disk_test_format(write,r);
    if (!e && shell_format_mode==2) r->supported_filesystems=0;
    return e;
}
static void format_request(struct files_app *a,int drive,unsigned options)
{
    a->format_request=1; a->format_drive=drive; a->format_options=options; a->format_result=FM_FORMAT_CANCEL;
    disk_test_settle(); assert(!a->format_request);
}
static void shell_format_requests(void (*present)(struct du_ui *,const char *,void *),void *ctx)
{
    fake_image_tree(); fake_create("/mnt/e",FM_DIR); disk_test_main=pthread_self();
    disk_test_queries=disk_test_formats=disk_test_flags=0; disk_test_error=shell_format_mode=0;
    disk_test_app=calloc(1,sizeof(*disk_test_app)); disk_test_ui=calloc(1,sizeof(*disk_test_ui));
    uint32_t *pixels=calloc(560*400,4); assert(disk_test_app && disk_test_ui && pixels);
    struct files_app *a=disk_test_app; struct du_ui *u=disk_test_ui;
    du_init(u,pixels,560,400); a->media_format=shell_format; a->media_image=copy_image;
    a->media.type[0]=CIUKI_MEDIA_FLOPPY; a->media.type[4]=CIUKI_MEDIA_USB; a->media.generation[4]=17;
    assert(!files_setup(a,u,&fake_vfs,FM_COMPUTER));
    /* SHFMT_OPT_FULL clears Quick; the request waits for the first listing, then a completed format answers 0 */
    format_request(a,4,FM_FORMAT_FULL|FM_FORMAT_SYSONLY);
    assert(du_dialog_id(u)==216 && !u->dialog.items[9].value && u->dialog.items[10].disabled && !u->dialog.items[10].value);
    assert(!a->format_options && a->format_result==FM_FORMAT_CANCEL);
    disk_test_frame(present,"shell format full",ctx);
    du_set_text(&u->dialog.items[8],"GAMES"); disk_test_accept(0); assert(du_dialog_id(u)==217);
    disk_test_accept(0); disk_test_settle();
    assert(disk_test_formats==1 && disk_test_flags==CIUKI_FORMAT_LONG_LABEL && du_dialog_id(u)==219 && a->format_result==FM_FORMAT_DONE);
    disk_test_press(DU_KEY_ESC);
    /* Without options Quick stays on; Cancel in the dialog, or No at the confirmation, answers SHFMT_CANCEL */
    format_request(a,4,0); assert(du_dialog_id(u)==216 && u->dialog.items[9].value);
    disk_test_press(DU_KEY_ESC); assert(!du_dialog_id(u) && a->format_result==FM_FORMAT_CANCEL && disk_test_formats==1);
    format_request(a,4,0); du_set_text(&u->dialog.items[8],"GAMES"); disk_test_accept(0); disk_test_accept(1);
    assert(!du_dialog_id(u) && a->format_result==FM_FORMAT_CANCEL && disk_test_formats==1);
    /* SHFMT_OPT_SYSONLY selects Copy system files where the dialog offers it, a diskette */
    format_request(a,0,FM_FORMAT_SYSONLY);
    assert(du_dialog_id(u)==216 && !u->dialog.items[10].disabled && u->dialog.items[10].value && u->dialog.items[9].value);
    disk_test_press(DU_KEY_ESC); assert(a->format_result==FM_FORMAT_CANCEL);
    /* C:, a fixed drive, and a letter without a removable disk cannot be formatted: no dialog, SHFMT_NOFORMAT */
    format_request(a,2,0); assert(!du_dialog_id(u) && a->format_result==FM_FORMAT_NOFORMAT);
    format_request(a,25,0); assert(!du_dialog_id(u) && a->format_result==FM_FORMAT_NOFORMAT);
    /* A disk no file system fits: the dialog's own error, then SHFMT_NOFORMAT */
    shell_format_mode=2; format_request(a,4,0);
    assert(du_dialog_id(u)==202 && a->format_result==FM_FORMAT_NOFORMAT); disk_test_press(DU_KEY_ESC);
    /* The disk information cannot be read, or the format fails: SHFMT_ERROR */
    shell_format_mode=0; disk_test_error=-EBUSY; format_request(a,4,0);
    assert(du_dialog_id(u)==202 && a->format_result==FM_FORMAT_ERROR); disk_test_press(DU_KEY_ESC); disk_test_error=0;
    shell_format_mode=1; format_request(a,4,0); du_set_text(&u->dialog.items[8],"GAMES"); disk_test_accept(0); disk_test_accept(0);
    disk_test_settle(); assert(du_dialog_id(u)==202 && a->format_result==FM_FORMAT_ERROR); disk_test_press(DU_KEY_ESC);
    /* A busy window holds the request until it is idle */
    shell_format_mode=0; assert(!files_disk_open(a,4,1)); disk_test_settle(); assert(du_dialog_id(u)==216);
    a->format_request=1; a->format_drive=4; a->format_result=FM_FORMAT_CANCEL; a->ui->service(a->ui,a);
    assert(a->format_request && du_dialog_id(u)==216); disk_test_press(DU_KEY_ESC);
    disk_test_settle(); assert(!a->format_request && du_dialog_id(u)==216); disk_test_press(DU_KEY_ESC);
    files_destroy(a); du_dialog_close(u); fake_assert_clean(); free(pixels); free(a); free(u);
    disk_test_app=NULL; disk_test_ui=NULL; shell_format_mode=0;
    puts("PASS fx-win16beta Format request: idle start, Full/system-files presets, completed/cancelled/no-format/error outcomes");
}
static int internet_cache(void *ctx,char path[FM_PATH])
{ (void)ctx;return snprintf(path,FM_PATH,"/InternetCache")>=FM_PATH ? -ENAMETOOLONG : 0; }
static void tool_entries(void (*present)(struct du_ui *,const char *,void *),void *ctx)
{
    fake_image_tree(); fake_create("/mnt/e",FM_DIR);
    fake_create("/InternetCache",FM_DIR);fake_file("/InternetCache/object",123,1);
    disk_test_app=calloc(1,sizeof(*disk_test_app)); disk_test_ui=calloc(1,sizeof(*disk_test_ui));
    uint32_t *pixels=calloc(560*400,4); assert(disk_test_app && disk_test_ui && pixels);
    struct files_app *a=disk_test_app; struct du_ui *u=disk_test_ui;
    struct fm_vfs cleanup_fs=fake_vfs;cleanup_fs.internet_cache=internet_cache;a->cleanup_fs=&cleanup_fs;
    du_init(u,pixels,560,400); a->media_defrag=maint_defrag; a->media_convert=maint_convert;
    a->media.generation[4]=17;
    assert(!files_setup(a,u,&fake_vfs,FM_COMPUTER)); disk_test_settle();
    a->disk_tool_request=FM_TOOL_DEFRAG; a->disk_tool_drive=-1; disk_test_settle();
    assert(du_dialog_id(u)==5300 && a->disk_tool_count==2);
    disk_test_frame(present,"System Tools drive selection",ctx);
    unsigned at=0; while (at<a->disk_tool_count && a->disk_tool_drives[at]!=4) at++;
    assert(at<a->disk_tool_count); u->dialog.items[4].active=at;
    disk_test_accept(0); disk_test_settle(); assert(du_dialog_id(u)==225);
    disk_test_press(DU_KEY_ESC);
    a->disk_tool_request=FM_TOOL_CLEANUP; a->disk_tool_drive=2; disk_test_settle();
    assert(du_dialog_id(u)==213 && !u->dialog.items[6].disabled);
    assert(strstr(u->dialog.items[6].text,"Temporary Internet files: 123") && !strstr(u->dialog.items[6].text,"unavailable"));
    disk_test_frame(present,"Disk Cleanup Internet cache",ctx);
    disk_test_press(DU_KEY_ESC);assert(fake_lookup("/InternetCache/object")>=0);
    a->disk_tool_request=FM_TOOL_CONVERT; a->disk_tool_drive=4;
    a->media.type[4]=CIUKI_MEDIA_USB; disk_test_settle();
    assert(du_dialog_id(u)==202); disk_test_press(DU_KEY_ESC);
    files_destroy(a); du_dialog_close(u); fake_assert_clean(); free(a); free(u); free(pixels);
    disk_test_app=NULL; disk_test_ui=NULL;
}
int main(int argc,char **argv)
{
    assert(argc<=2);
    disk_ui_scenario(argc==2 ? review_frame : NULL,argc==2 ? argv[1] : NULL);
    maintenance_ui_scenario(argc==2 ? review_frame : NULL,argc==2 ? argv[1] : NULL);
    lifetimes();
    format_progress_tests(argc==2 ? argv[1] : NULL);
    tool_entries(argc==2 ? review_frame : NULL,argc==2 ? argv[1] : NULL);
    shell_format_requests(argc==2 ? review_frame : NULL,argc==2 ? argv[1] : NULL);
    copy_disk_scenario(argc==2 ? review_frame : NULL,argc==2 ? argv[1] : NULL);
    backup_ui_scenario(argc==2 ? review_frame : NULL,argc==2 ? argv[1] : NULL);
    blank_ui_scenario(argc==2 ? review_frame : NULL,argc==2 ? argv[1] : NULL);
    exfat_ui_scenario(argc==2 ? review_frame : NULL,argc==2 ? argv[1] : NULL);
    puts("PASS fx-usbstick round 4 Format dialog: exFAT offered and proposed, exFAT and FAT label rules, exFAT run and summary");
    puts("PASS fx-usbstick round 5 Format dialog: 104-byte record, 11-character accented exFAT label in long_label, 3 TiB capacity");
    puts("PASS G29b maintenance dialogs: analysis/map/Settings, Start/Pause/Stop, write restart, busy, conversion warnings/refusal/cancel/success");
    puts("PASS G29 disk dialogs: worker-only I/O, drive scope, preview, Cancel, confirmation, cleanup, format choices/label/full, busy refusal, allocation warnings and Cleanup action");
    return 0;
}
