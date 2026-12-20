/* SPDX-License-Identifier: MIT
 * G29 disk dialogs. Included by app.c; no filesystem I/O in a UI callback. */
#include "cleanup.h"
#include "system_disk.h"
#include "maintenance_ui.inc"

/* Keep main disk dialogs (212..224), G29b (225..227), Find (228), and G8 (240..244). */
enum {
    D_DISK_SCAN=212, D_CLEANUP, D_CLEAN_CONFIRM, D_DISK_PROGRESS,
    D_FORMAT, D_FORMAT_CONFIRM, D_LOW_DISK, D_DISK_SUMMARY, D_COPY_SOURCE, D_COPY_DEST, D_COPY_CONFIRM, D_BACKUP, D_BACKUP_CONFIRM
};
enum { DISK_CLEAN_SCAN=1, DISK_FORMAT_QUERY, DISK_CLEAN_RUN, DISK_FORMAT_RUN, DISK_SPACE_QUERY, DISK_COPY_READ, DISK_COPY_WRITE, DISK_BACKUP_RUN };
struct files_disk {
    pthread_mutex_t lock;
    pthread_t thread;
    struct files_app *app;
    struct fm_vfs fs;
    struct fm_cleanup *cleanup;
    struct fm_cleanup_progress view;
    struct ciuki_media_format format;
    struct ciuki_media_space space;
    struct ciuki_floppy_image image;
    void *image_data;
    unsigned source;
    uint32_t source_generation;
    int (*image_call)(int,struct ciuki_floppy_image *,void *);
    int (*load_call)(unsigned);
    int (*state_call)(struct ciuki_media_state *);
    int (*format_call)(int,struct ciuki_media_format *);
    int (*format_status)(int,struct ciuki_media_format_status *);
    int (*space_call)(unsigned,struct ciuki_media_space *);
    int (*backup_call)(int,const char *,const char *,const char *,const char *,enum bk_replace,const struct bk_callbacks *,struct bk_result *);
    char archive[FM_PATH], backup_source[FM_PATH], base[FM_PATH], restore_root[FM_PATH];
    int backup_mode, backup_page, backup_compress, backup_compare, backup_system;
    unsigned backup_invalid;
    enum bk_replace replace;
    struct bk_result backup_result;
    unsigned drive, selected;
    int mode, started, done, error, cancel, warning;
    int system_files, system_only, system_committing;
};
/* Native Files delegates session warnings to the desktop broker (ER-6);
 * standalone UI fixtures retain their allocation-triggered warning path. */
static struct du_item disk_pages[]={{.text={N_("Options")}}};   /* translated at use (disk_pages_text) */
static void disk_pages_text(struct du_item *pages,unsigned count)
{ for (unsigned i=0;i<count;i++) pages[i].text[0]=_(pages[i].text[0]); }
static const char *const disk_categories[]={N_("Temporary files (older than one week)"),N_("Recycle Bin"),N_("Temporary Internet files")};

static int disk_cancelled(void *ctx)
{ struct files_disk *w=ctx; return __atomic_load_n(&w->cancel,__ATOMIC_ACQUIRE); }
int files_disk_busy(const struct files_app *a)
{ return (a->disk && a->disk->started) || maintenance_busy(a); }
static void disk_publish(struct files_disk *w)
{
    struct fm_cleanup_progress p; fm_cleanup_progress(w->cleanup,&p);
    pthread_mutex_lock(&w->lock); w->view=p; pthread_mutex_unlock(&w->lock);
    du_wake(w->app->ui);
}
static void disk_backup_progress(void *ctx,const char *path,const struct bk_result *result)
{
    (void)path; struct files_disk *w=ctx;
    pthread_mutex_lock(&w->lock); w->backup_result=*result; pthread_mutex_unlock(&w->lock);
    du_wake(w->app->ui);
}
static void *disk_run(void *ctx)
{
    struct files_disk *w=ctx; int error=0;
    if (w->mode==DISK_CLEAN_SCAN)
        error=fm_cleanup_scan_cancelable(&w->fs,(char)('A'+w->drive),(int64_t)time(NULL),disk_cancelled,w,&w->cleanup);
    else if (w->mode==DISK_CLEAN_RUN) {
        error=fm_cleanup_start(w->cleanup,w->selected);
        uint64_t published=0;
        if (!error) for (;;) {
            if (disk_cancelled(w)) fm_cleanup_cancel(w->cleanup);
            int more=fm_cleanup_step(w->cleanup);
            uint64_t now=job_now();
            if (!more || now-published>=100000000ull) { disk_publish(w); published=now; }
            if (!more) break;
        }
    } else if (w->mode==DISK_SPACE_QUERY)
        error=w->space_call ? w->space_call(w->drive,&w->space) : -ENOSYS;
    else if (w->mode==DISK_BACKUP_RUN) {
        const struct bk_callbacks cb={.ctx=w,.cancel=disk_cancelled,.progress=disk_backup_progress,
                                      .options=(w->backup_compress ? 0 : BK_QIC_RAW)|(w->backup_compare && w->backup_mode<2 ? BK_COMPARE_AFTER : 0)|
                                               (w->backup_system && !w->backup_mode ? BK_SYSTEM_RECOVERY : 0)};
        struct bk_result result={0};
        error=w->backup_call ? w->backup_call(w->backup_mode,w->archive,w->backup_source,w->base,w->restore_root,w->replace,&cb,&result) : -ENOSYS;
        pthread_mutex_lock(&w->lock); w->backup_result=result; pthread_mutex_unlock(&w->lock);
    }
    else if (w->mode==DISK_COPY_READ || w->mode==DISK_COPY_WRITE) {
        if (!w->image_call || !w->load_call || !w->state_call || !w->format_call) error=-ENOSYS;
        if (!error && disk_cancelled(w)) error=-ECANCELED;
        if (!error) error=w->load_call(w->drive);
        struct ciuki_media_state state={0};
        if (!error) error=w->state_call(&state);
        if (!error && (!(state.removable_mask&(1u<<w->drive)) || state.type[w->drive]!=CIUKI_MEDIA_FLOPPY)) error=-ENXIO;
        struct ciuki_media_format format={.version=CIUKI_MEDIA_VERSION,.size=sizeof(format),.drive=w->drive};
        if (!error) { format.generation=state.generation[w->drive]; error=w->format_call(0,&format); }
        if (!error && w->mode==DISK_COPY_READ) {
            if (!format.sectors || format.sectors>5760) error=-EINVAL;
            else { free(w->image_data); w->image_data=malloc((size_t)format.sectors*512); if (!w->image_data) error=-ENOMEM; }
            if (!error) { w->image=(struct ciuki_floppy_image){.version=CIUKI_MEDIA_VERSION,.size=sizeof(w->image),.sectors=format.sectors}; w->source_generation=format.generation; }
        }
        if (!error && (format.sectors!=w->image.sectors || (w->mode==DISK_COPY_WRITE && w->source==w->drive && format.generation==w->source_generation))) error=-EINVAL;
        if (!error && disk_cancelled(w)) error=-ECANCELED;
        if (!error) { w->image.drive=w->drive; w->image.generation=format.generation; error=w->image_call(w->mode==DISK_COPY_WRITE,&w->image,w->image_data); }
        if (!error && w->mode==DISK_COPY_READ && disk_cancelled(w)) error=-ECANCELED;
    }
    else {
        if (!w->system_only || w->mode!=DISK_FORMAT_RUN)
            error=w->format_call ? w->format_call(w->mode==DISK_FORMAT_RUN,&w->format) : -ENOSYS;
        if (!error && w->mode==DISK_FORMAT_RUN && w->system_files) {
            struct fm_system_disk request={.drive=w->drive,.generation=w->format.generation,
                .sectors=w->format.sectors,.image=w->image_call,.cancel=disk_cancelled,.ctx=w};
            __atomic_store_n(&w->system_committing,1,__ATOMIC_RELEASE);
            error=fm_system_disk_install(&w->fs,&request);
            __atomic_store_n(&w->system_committing,0,__ATOMIC_RELEASE);
        }
    }
    pthread_mutex_lock(&w->lock); w->error=error; w->done=1; pthread_mutex_unlock(&w->lock);
    du_wake(w->app->ui);
    return NULL;
}
static void disk_wait_dialog(struct files_app *a,int mode)
{
    const char *title=mode==DISK_CLEAN_SCAN ? _("Disk Cleanup") : mode==DISK_FORMAT_QUERY ? _("Format") :
                      mode==DISK_CLEAN_RUN ? _("Disk Cleanup") : mode==DISK_BACKUP_RUN ? _("Backup") : (mode==DISK_COPY_READ || mode==DISK_COPY_WRITE) ? _("Copy Disk") : _("Format");
    const char *text=mode==DISK_CLEAN_SCAN ? _("Calculating how much space can be freed...") :
                     mode==DISK_FORMAT_QUERY ? _("Reading removable disk information...") :
                     mode==DISK_CLEAN_RUN ? _("Removing selected files...") : mode==DISK_BACKUP_RUN ? _("Processing the backup job...") : mode==DISK_COPY_READ ? _("Reading the source disk...") : mode==DISK_COPY_WRITE ? _("Writing and verifying the destination disk...") : _("Formatting disk. Please wait.");
    du_progress(a->ui,mode==DISK_CLEAN_SCAN || mode==DISK_FORMAT_QUERY ? D_DISK_SCAN : D_DISK_PROGRESS,title,text,0,0);
    if ((mode==DISK_FORMAT_RUN && !a->disk->format_status) || mode==DISK_COPY_WRITE) a->ui->dialog.items[0].disabled=1;
}
static int disk_launch(struct files_app *a,int mode)
{
    struct files_disk *w=a->disk;
    if (!w || w->started) return -EBUSY;
    w->mode=mode; w->done=0; w->error=0; memset(&w->view,0,sizeof(w->view));
    __atomic_store_n(&w->cancel,0,__ATOMIC_RELEASE);
    int e=pthread_create(&w->thread,NULL,disk_run,w);
    if (e) { error_box(a,_("Disk tools"),_("Cannot start the disk tool:"),-e); return -e; }
    w->started=1;
    if (mode!=DISK_SPACE_QUERY) disk_wait_dialog(a,mode);
    return 0;
}
static void disk_stop(struct files_app *a)
{
    maintenance_stop(a);
    struct files_disk *w=a->disk;
    if (!w) return;
    __atomic_store_n(&w->cancel,1,__ATOMIC_RELEASE);
    if (w->started && w->mode==DISK_FORMAT_RUN && w->format_status) {
        struct ciuki_media_format_status status={.version=CIUKI_MEDIA_VERSION,.size=sizeof(status),.drive=w->drive,.generation=w->format.generation};
        (void)w->format_status(1,&status);
    }
    if (w->started) pthread_join(w->thread,NULL);
    fm_cleanup_destroy(w->cleanup);
    pthread_mutex_destroy(&w->lock); free(w->image_data); free(w); a->disk=NULL;
}
static int disk_close_request(struct files_app *a)
{
    if (maintenance_busy(a)) {
        struct files_maintenance *m=a->maintenance;
        if (m->mode==M_CONVERT) { if (a->close_declined) a->close_declined(a); }
        else {
            a->close_pending=1; pthread_mutex_lock(&m->lock); m->stop=1; m->pause=0;
            pthread_cond_broadcast(&m->changed); pthread_mutex_unlock(&m->lock);
        }
        return 0;
    }
    struct files_disk *w=a->disk;
    if ((w->mode==DISK_FORMAT_RUN && !w->format_status) || w->mode==DISK_COPY_WRITE) {
        if (a->close_declined) a->close_declined(a);
    } else {
        a->close_pending=1;
        __atomic_store_n(&w->cancel,1,__ATOMIC_RELEASE);
    }
    return 0;
}
static int disk_target(const struct files_app *a)
{
    if (!a->model.path[0]) {
        if (fm_selected(&a->model,NULL)!=1 || a->model.active>=a->model.count) return -1;
        char path[FM_PATH];
        if (fm_entry_path(&a->model,a->model.active,path) || !fm_drive_root(path)) return -1;
        return !strcmp(path,"/") ? 2 : media_drive(path);
    }
    return fm_drive_root(a->model.path) ? (!strcmp(a->model.path,"/") ? 2 : media_drive(a->model.path)) : -1;
}
int files_disk_open(struct files_app *a,unsigned drive,int format)
{
    if (drive>=26 || a->loading || a->job_active || files_disk_busy(a) || du_dialog_id(a->ui)) return -EBUSY;
    if (!format && drive<2) return -EOPNOTSUPP;
    if (format && (drive==2 || (a->media.type[drive]!=CIUKI_MEDIA_USB && a->media.type[drive]!=CIUKI_MEDIA_FLOPPY))) return -EINVAL;
    if (a->reading) { a->disk_drive=(int)drive; a->disk_pending=format ? 2 : 1; return 0; }
    disk_stop(a);
    struct files_disk *w=calloc(1,sizeof(*w));
    if (!w) return -ENOMEM;
    int e=pthread_mutex_init(&w->lock,NULL); if (e) { free(w); return -e; }
    a->disk=w; w->app=a; w->drive=drive;
    w->fs=*(a->cleanup_fs ? a->cleanup_fs : &a->model.fs);
    w->format_call=a->media_format; w->space_call=a->media_space;
    w->image_call=a->media_image;
    w->format_status=a->media_format_status;
    w->format=(struct ciuki_media_format){.version=CIUKI_MEDIA_VERSION,.size=sizeof(w->format),
        .drive=drive,.generation=a->media.generation[drive]};
    return disk_launch(a,format ? DISK_FORMAT_QUERY : DISK_CLEAN_SCAN);
}
static void disk_sheet(struct files_app *a,int id,const char *title,const char *button)
{
    disk_pages_text(disk_pages,1);
    du_property_sheet(a->ui,id,title,510,350,disk_pages,1);
    du_set_text(&a->ui->dialog.items[0],button);
    a->ui->dialog.items[2].hidden=1; a->ui->dialog.items[2].disabled=1;
}
static void disk_backup_capture(struct files_app *a)
{
    struct files_disk *w=a->disk; struct du_dialog *d=&a->ui->dialog;
    w->backup_invalid&=~(1u<<w->backup_page);
    const char *inputs[2]; char *outputs[2]; unsigned count=1;
    if (!w->backup_page) {
        for (unsigned i=0;i<4;i++) if (d->items[4+i].value) w->backup_mode=(int)i;
        if (d->items[11].value) w->backup_mode=4;    /* fx-bc-st2: Compare */
        w->backup_compare=d->items[12].value;
        w->backup_system=d->items[13].value;   /* fx-bc-st2 */
        inputs[0]=d->items[9].text; outputs[0]=w->archive;
        w->backup_compress=d->items[10].value;
    } else if (w->backup_page==1) {
        inputs[0]=d->items[5].text; outputs[0]=w->backup_source;
        inputs[1]=d->items[7].text; outputs[1]=w->base; count=2;
    } else {
        inputs[0]=d->items[5].text; outputs[0]=w->restore_root;
        for (unsigned i=0;i<3;i++) if (d->items[6+i].value) w->replace=(enum bk_replace)i;
    }
    for (unsigned i=0;i<count;i++) {
        size_t n=strlen(inputs[i]);
        if (n>=FM_PATH) w->backup_invalid|=1u<<w->backup_page;
        else memcpy(outputs[i],inputs[i],n+1);
    }
}
static void disk_backup_page(struct files_app *a)
{
    struct files_disk *w=a->disk; struct du_dialog *d=&a->ui->dialog;
    for (unsigned i=4;i<DU_DIALOG_ITEMS;i++) memset(&d->items[i],0,sizeof(d->items[i]));
    d->count=4; w->backup_page=d->items[3].active;
    if (!w->backup_page) {
        static const char *const modes[]={NC_("dialog:files-backup-job", "&Full"),NC_("dialog:files-backup-job", "&Differential"),NC_("dialog:files-backup-job", "&Verify"),NC_("dialog:files-backup-job", "&Restore"),NC_("dialog:files-backup-job", "C&ompare")};
        /* fx-bc-st2: Compare is the fifth job (Microsoft Backup 98); item 11. */
        for (unsigned i=0;i<5;i++) du_property_control(a->ui,i<4 ? 4+i : 11,DU_RADIO,i<4 ? 650+(int)i : 654,(struct du_rect){16+(int)i*96,92,94,24},C_("dialog:files-backup-job", modes[i]))->value=(int)i==w->backup_mode;
        du_property_control(a->ui,8,DU_LABEL,0,(struct du_rect){20,140,100,24},_("Archive:"));
        du_property_control(a->ui,9,DU_EDIT,660,(struct du_rect){125,138,355,24},w->archive);
        du_property_control(a->ui,10,DU_CHECKBOX,664,(struct du_rect){24,174,450,24},_("Compress data in Microsoft .qic archives"))->value=w->backup_compress;
        du_property_control(a->ui,12,DU_CHECKBOX,665,(struct du_rect){24,202,460,24},_("Co&mpare original and backup files after backing up"))->value=w->backup_compare;
        du_property_control(a->ui,13,DU_CHECKBOX,666,(struct du_rect){24,230,460,24},_("Also save a S&ystem Recovery set (administrators, Full only)"))->value=w->backup_system;
        snprintf(d->text,sizeof(d->text),_("Use .qic for Windows 95/98 interchange, .cbk for Ciuki archives.\nSelect files and restore options on the other tabs."));
    } else if (w->backup_page==1) {
        du_property_control(a->ui,4,DU_LABEL,0,(struct du_rect){20,92,112,24},_("Files / folder:"));
        du_property_control(a->ui,5,DU_EDIT,661,(struct du_rect){134,90,350,24},w->backup_source);
        du_property_control(a->ui,6,DU_LABEL,0,(struct du_rect){20,140,112,24},_("Full backup:"));
        du_property_control(a->ui,7,DU_EDIT,662,(struct du_rect){134,138,350,24},w->base);
        snprintf(d->text,sizeof(d->text),_("Full: copy the selected file or folder and its subfolders.\nDifferential: use the full backup's fixed file set."));
    } else {
        du_property_control(a->ui,4,DU_LABEL,0,(struct du_rect){20,92,112,24},_("Restore folder:"));
        du_property_control(a->ui,5,DU_EDIT,663,(struct du_rect){134,90,350,24},w->restore_root);
        static const char *const policies[]={NC_("dialog:files-backup-restore", "&Never replace files"),NC_("dialog:files-backup-restore", "Replace only &older files"),NC_("dialog:files-backup-restore", "Replace files &always")};
        for (unsigned i=0;i<3;i++) du_property_control(a->ui,6+i,DU_RADIO,670+(int)i,(struct du_rect){24,142+(int)i*34,430,24},C_("dialog:files-backup-restore", policies[i]))->value=i==(unsigned)w->replace;
        snprintf(d->text,sizeof(d->text),_("Leave the restore folder blank for original locations.\nAn alternate folder preserves the complete original path."));
    }
    d->focus=0; du_invalidate(a->ui,d->box);
}
static void disk_backup_changed(struct du_ui *u,const struct du_event *e,void *ctx)
{
    struct files_app *a=ctx;
    if (e->type==DU_EV_SELECT && u->dialog.items[3].active!=(unsigned)a->disk->backup_page) {
        disk_backup_capture(a); disk_backup_page(a);
    }
}
static int disk_backup_accept(struct du_ui *u,int button,void *ctx)
{
    if (button) return 0;
    struct files_app *a=ctx; struct files_disk *w=a->disk; disk_backup_capture(a);
    if (w->backup_invalid) return du_dialog_problem(u,DU_DLG_ICON_WARNING,"%s",_("A path is too long."));
    char *outputs[]={w->archive,w->backup_source,w->base,w->restore_root};
    for (unsigned i=0;i<4;i++) {
        if (!outputs[i][0] && i>1) continue;
        char path[FM_PATH];
        if (fm_posix_path(path,outputs[i]) || path[0]!='/') {
            return du_dialog_problem(u,DU_DLG_ICON_WARNING,"%s",_("Enter absolute file or folder paths."));
        }
        memcpy(outputs[i],path,strlen(path)+1);
    }
    if (w->backup_mode==1 && !w->base[0]) return du_dialog_problem(u,DU_DLG_ICON_WARNING,"%s",_("Differential needs the full backup's catalog."));
    return 0;
}
int files_backup_open(struct files_app *a,const char *source,const char *archive,int mode)
{
    if (!a->backup_call) return -ENOSYS;
    if (mode<0 || mode>4 || a->loading || a->reading || a->job_active || files_disk_busy(a) || du_dialog_id(a->ui)) return -EBUSY;
    disk_stop(a); struct files_disk *w=calloc(1,sizeof(*w)); if (!w) return -ENOMEM;
    int e=pthread_mutex_init(&w->lock,NULL); if (e) { free(w); return -e; }
    a->disk=w; w->app=a; w->backup_call=a->backup_call; w->backup_mode=mode; w->replace=BK_OLDER;w->backup_compress=1;
    snprintf(w->archive,sizeof(w->archive),"%s",archive ? archive : "/Documents/Backup.cbk");
    snprintf(w->backup_source,sizeof(w->backup_source),"%s",source ? source : profile_home());
    static struct du_item pages[]={{.text={N_("Job")}},{.text={N_("Files")}},{.text={N_("Restore")}}};
    disk_pages_text(pages,3);
    du_property_sheet(a->ui,D_BACKUP,_("Backup"),510,350,pages,3);
    struct du_dialog *d=&a->ui->dialog; d->accept=disk_backup_accept; d->accept_ctx=a;
    d->changed=disk_backup_changed; d->sheet_ctx=a; d->items[2].hidden=d->items[2].disabled=1;
    du_set_text(&d->items[0],_("&Start")); disk_backup_page(a);
    return 0;
}
int files_copy_disk_open(struct files_app *a,unsigned drive)
{
    if (drive>=2 || a->loading || a->reading || a->job_active || files_disk_busy(a) || du_dialog_id(a->ui)) return -EBUSY;
    if (!a->media_image || a->media.type[drive]!=CIUKI_MEDIA_FLOPPY) return -ENODEV;
    disk_stop(a);
    struct files_disk *w=calloc(1,sizeof(*w)); if (!w) return -ENOMEM;
    int e=pthread_mutex_init(&w->lock,NULL); if (e) { free(w); return -e; }
    a->disk=w; w->app=a; w->drive=drive; w->source=drive; w->image_call=a->media_image;
    w->load_call=a->media_load; w->state_call=a->media_read; w->format_call=a->media_format;
    char text[160]; snprintf(text,sizeof(text),_("Insert the SOURCE disk into drive %c:.\nThe complete disk will be read before you insert the destination."),'A'+drive);
    const char *buttons[] = {_("&Read source"), _("Cancel")};
    du_message(a->ui,D_COPY_SOURCE,_("Copy Disk"),text,DU_DLG_ICON_INFO,buttons,2,0,1);
    return 0;
}
static int disk_copy_accept(struct du_ui *u,int button,void *ctx)
{
    struct files_app *a=ctx; if (!button) a->disk->drive=u->dialog.items[5].value ? 1 : 0;
    return 0;
}
static void disk_copy_destination(struct files_app *a)
{
    disk_sheet(a,D_COPY_DEST,_("Copy Disk - Destination"),_("&Next"));
    struct du_dialog *d=&a->ui->dialog; d->accept=disk_copy_accept; d->accept_ctx=a;
    snprintf(d->text,sizeof(d->text),_("Source read successfully. Choose the destination drive.\nFor a single drive, choose the source drive again."));
    for (unsigned drive=0;drive<2;drive++) {
        struct du_widget *b=du_property_control(a->ui,4+drive,DU_RADIO,640+(int)drive,(struct du_rect){24,90+(int)drive*32,250,24},drive ? _("Drive &B:") : _("Drive &A:"));
        b->value=drive==a->disk->source; b->disabled=a->media.type[drive]!=CIUKI_MEDIA_FLOPPY;
    }
}
/* fx-usbstick round 4: the file-system choices, exFAT after the FAT
 * widths (bit 1<<i of supported_filesystems, CIUKI_FORMAT_EXFAT for i=3).
 * The exFAT radio is item 12, after the dialog's existing controls. */
#define DISK_FORMAT_FAMILIES 4u
static const unsigned disk_format_families[DISK_FORMAT_FAMILIES]={12,16,32,CIUKI_FORMAT_FS_EXFAT};
static unsigned disk_format_item(unsigned i) { return i<3 ? 4+i : 12; }
static int disk_options_accept(struct du_ui *u,int button,void *ctx)
{
    struct files_app *a=ctx; struct files_disk *w=a->disk;
    if (button!=0) return 0;
    if (du_dialog_id(u)==D_CLEANUP) {
        unsigned mask=0;
        for (unsigned i=0;i<FM_CLEAN_CATEGORIES;i++)
            if (!u->dialog.items[4+i].disabled && u->dialog.items[4+i].value) mask|=FM_CLEAN_MASK(i);
        if (!mask) return du_dialog_problem(u,DU_DLG_ICON_WARNING,"%s",_("Select the file categories to remove."));
        w->selected=mask;
    } else {
        unsigned family=0;
        for (unsigned i=0;i<DISK_FORMAT_FAMILIES;i++) {
            const struct du_widget *b=&u->dialog.items[disk_format_item(i)];
            if (b->value && !b->disabled) family=disk_format_families[i];
        }
        if (!family) return 1;
        const char *label=u->dialog.items[8].text; size_t n=strlen(label);
        /* fx-usbstick round 5: an exFAT label is 11 UTF-16 units of any
         * script (a character above U+FFFF counts two), carried whole in
         * long_label; a FAT label is 11 bytes. fx-nestdlg: errors are owned boxes. */
        int exfat=family==CIUKI_FORMAT_FS_EXFAT;
        size_t units=0;
        for (size_t i=0;i<n;i++) if (((unsigned char)label[i]&0xc0)!=0x80) units+=(unsigned char)label[i]>=0xf0 ? 2 : 1;
        if ((exfat ? units : n)>11 || n>=sizeof(w->format.long_label))
            return du_dialog_problem(u,DU_DLG_ICON_WARNING,"%s",_("The label must be at most 11 characters."));
        /* fx-usbstick round 4: an exFAT label keeps its case and may hold
         * any character but controls and " * / : < > ? \ | (Microsoft exFAT
         * specification 7.3.3 and Table 35); FAT keeps the 8.3 label rules. */
        for (unsigned i=0;i<n;i++) if ((unsigned char)label[i]<32 || (!exfat && (unsigned char)label[i]>126) ||
                                      strchr(exfat ? "\"*/:<>?\\|" : "*?.,;:/\\|+=<>[]\"",label[i])) {
            return du_dialog_problem(u,DU_DLG_ICON_WARNING,"%s",_("The volume label contains an invalid character."));
        }
        w->format.filesystem=family;
        w->format.flags=u->dialog.items[9].value ? CIUKI_FORMAT_QUICK : w->drive<2 ? CIUKI_FORMAT_LOW_LEVEL : 0;
        w->system_only=!u->dialog.items[11].disabled && u->dialog.items[11].value;
        w->system_files=w->system_only || (!u->dialog.items[10].disabled && u->dialog.items[10].value);
        if (w->system_files && (family!=12 || w->drive>=2)) {
            return du_dialog_problem(u,DU_DLG_ICON_WARNING,"%s",_("System disks require a FAT12 diskette."));
        }
        memset(w->format.long_label,0,sizeof(w->format.long_label));
        memcpy(w->format.long_label,label,n+1);
        w->format.flags|=CIUKI_FORMAT_LONG_LABEL;
    }
    return 0;
}
static void disk_cleanup_options(struct files_app *a)
{
    struct files_disk *w=a->disk; char title[64];
    snprintf(title,sizeof(title),_("Disk Cleanup for %c:"),'A'+w->drive);
    disk_sheet(a,D_CLEANUP,title,_("&Clean up"));
    struct du_dialog *d=&a->ui->dialog;
    d->accept=disk_options_accept; d->accept_ctx=a;
    snprintf(d->text,sizeof(d->text),_("Select files to delete permanently:"));
    for (unsigned i=0;i<FM_CLEAN_CATEGORIES;i++) {
        const struct fm_cleanup_category *category=fm_cleanup_category(w->cleanup,i);
        char amount[48],label[240]; files_size_text(amount,sizeof(amount),category->bytes);
        snprintf(label,sizeof(label),i==FM_CLEAN_INTERNET && !category->available ? _("%s (unavailable): %s") : "%s: %s",_(disk_categories[i]),amount);
        struct du_widget *b=du_property_control(a->ui,4+i,DU_CHECKBOX,600+(int)i,(struct du_rect){24,76+(int)i*34,450,26},label);
        b->disabled=!category->available || !category->items;
    }
    du_property_control(a->ui,7,DU_LABEL,0,(struct du_rect){24,194,450,42},_("Recent temporary files and browser settings are kept."));
    struct fm_cleanup_progress view; fm_cleanup_progress(w->cleanup,&view);
    if (view.errors) {
        char warning[100]; snprintf(warning,sizeof(warning),_("%u file(s) could not be inspected; the estimate is incomplete."),view.errors);
        du_property_control(a->ui,8,DU_LABEL,0,(struct du_rect){24,225,450,24},warning);
    }
}
static void disk_format_paint(struct du_ui *u,void *ctx)
{
    (void)ctx;
    int x=u->dialog.items[9].box.x,y=u->dialog.items[9].box.y+38;
    du_text(&u->canvas,x,y+62,_("Formatting erases all files; system-files-only keeps them."),DU_INK);
}
static void disk_format_options(struct files_app *a)
{
    struct files_disk *w=a->disk; char title[48],size[48];
    snprintf(title,sizeof(title),_("Format %c:"),'A'+w->drive);
    disk_sheet(a,D_FORMAT,title,_("&Start"));
    struct du_dialog *d=&a->ui->dialog; d->accept=disk_options_accept; d->accept_ctx=a;
    d->paint=disk_format_paint;
    files_size_text(size,sizeof(size),w->format.total_sectors*512);
    snprintf(d->text,sizeof(d->text),_("Capacity: %s    File system:"),size);
    static const char *const labels[DISK_FORMAT_FAMILIES]={"FAT12","FAT16","FAT32","exFAT"};
    for (unsigned i=0;i<DISK_FORMAT_FAMILIES;i++) {
        struct du_widget *b=du_property_control(a->ui,disk_format_item(i),DU_RADIO,620+(int)i,(struct du_rect){24+(int)i*112,73,104,24},labels[i]);
        b->value=w->format.filesystem==disk_format_families[i]; b->disabled=!(w->format.supported_filesystems & (1u<<i));
    }
    du_property_control(a->ui,7,DU_LABEL,0,(struct du_rect){24,111,105,24},_("Volume &label:"));
    du_property_control(a->ui,8,DU_EDIT,628,(struct du_rect){132,110,230,24},w->format.long_label);
    du_property_control(a->ui,9,DU_CHECKBOX,629,(struct du_rect){24,148,400,24},_("&Quick format (skip the surface check)"))->value=1;
    du_property_control(a->ui,10,DU_CHECKBOX,630,(struct du_rect){24,180,450,24},_("Copy &system files (unified CiukiDOS)"))->disabled=w->drive>=2 || !w->image_call;
    du_property_control(a->ui,11,DU_CHECKBOX,631,(struct du_rect){24,210,450,24},_("Copy system files &only (keep existing files)"))->disabled=w->drive>=2 || !w->image_call || w->format.filesystem!=12;
    /* fx-win16beta round 3: SHFormatDrive's options preset the dialog, which the user can still change (Microsoft
     * Learn, SHFormatDrive: they "alter the default format options in the dialog box"): SHFMT_OPT_FULL clears Quick,
     * SHFMT_OPT_SYSONLY selects the startup disk (the system files copied after the format). */
    if (a->format_options & FM_FORMAT_FULL) d->items[9].value=0;
    if ((a->format_options & FM_FORMAT_SYSONLY) && !d->items[10].disabled) d->items[10].value=1;
    a->format_options=0;
}
enum { D_DISK_TOOL=5300, W_DISK_TOOL };
static void disk_tool_queue(struct files_app *a,int tool,unsigned drive)
{
    a->disk_drive=(int)drive;
    a->disk_pending=tool==FM_TOOL_DEFRAG ? 4 : tool==FM_TOOL_CONVERT ? 5 : tool==FM_TOOL_BACKUP ? 6 : 1;
}
static int disk_tool_accept(struct du_ui *u,int button,void *ctx)
{
    struct files_app *a=ctx;
    if (button==0) {
        unsigned at=u->dialog.items[4].active;
        if (at>=a->disk_tool_count) return 1;
        disk_tool_queue(a,a->disk_tool_active,a->disk_tool_drives[at]);
    }
    return 0;
}
static void disk_tool_choose(struct files_app *a,int tool)
{
    a->disk_tool_count=0; a->disk_tool_active=tool;
    for (unsigned i=0;i<a->model.count;i++) {
        char path[FM_PATH];
        if (fm_entry_path(&a->model,i,path) || !fm_drive_root(path)) continue;
        int d=fm_volume(path)-'A';
        if (d<2 || d>=26 || a->media.type[d]==CIUKI_MEDIA_OPTICAL) continue;
        if (tool==FM_TOOL_CONVERT && a->media.type[d]!=CIUKI_MEDIA_NONE) continue;
        unsigned k=a->disk_tool_count++;
        snprintf(a->disk_tool_labels[k],sizeof(a->disk_tool_labels[k]),_("Drive %c:"),'A'+d);
        a->disk_tool_items[k]=(struct du_item){.text={a->disk_tool_labels[k]}};
        a->disk_tool_drives[k]=(unsigned)d;
    }
    disk_pages_text(disk_pages,1);
    du_property_sheet(a->ui,D_DISK_TOOL,_(fm_disk_tools[tool-1].label),400,300,disk_pages,1);
    struct du_dialog *d=&a->ui->dialog;
    d->accept=disk_tool_accept; d->accept_ctx=a; d->items[2].hidden=d->items[2].disabled=1;
    du_set_text(&d->items[0],_("&Select")); d->items[0].disabled=!a->disk_tool_count;
    snprintf(d->text,sizeof(d->text),_("Select the drive to use:"));
    struct du_widget *list=du_property_control(a->ui,4,DU_LISTVIEW,W_DISK_TOOL,(struct du_rect){24,78,350,150},_("No supported drive is available."));
    list->items=a->disk_tool_items; list->count=a->disk_tool_count; list->view=DU_LIST;
    d->focus=4;
}
static int disk_dialog_result(struct files_app *a,const struct du_event *e)
{
    if (e->id==D_DISK_TOOL) return 1;
    if (maintenance_result(a,e)) return 1;
    struct files_disk *w=a->disk;
    if (!w || e->id<D_DISK_SCAN || e->id>D_BACKUP_CONFIRM) return 0;
    switch (e->id) {
    case D_DISK_SCAN: case D_DISK_PROGRESS:
        if ((w->mode!=DISK_FORMAT_RUN || w->format_status) && w->mode!=DISK_COPY_WRITE) __atomic_store_n(&w->cancel,1,__ATOMIC_RELEASE);
        if (w->started) disk_wait_dialog(a,w->mode);
        break;
    case D_BACKUP:
        if (!e->index) {
            const char *text=w->backup_mode==4 ? _("Compare the backup with the files on the disk?\nA blank restore folder compares the original locations.") : w->backup_mode==3 ? _("Restore files using the selected overwrite policy?\nExisting files may be replaced. A blank restore folder means original locations.") : w->backup_mode==2 ? _("Verify the complete backup catalog and every file checksum?") : _("Create this backup job?\nIf the archive already exists, it will be replaced after the new archive is complete.");
            du_message(a->ui,D_BACKUP_CONFIRM,_("Confirm Backup"),text,DU_DLG_ICON_WARNING,yes_no,2,1,1);
        }
        break;
    case D_BACKUP_CONFIRM:
        if (!e->index) (void)disk_launch(a,DISK_BACKUP_RUN);
        break;
    case D_COPY_SOURCE:
        if (!e->index) (void)disk_launch(a,DISK_COPY_READ);
        break;
    case D_COPY_DEST:
        if (!e->index) {
            char text[240]; snprintf(text,sizeof(text),_("Insert the DESTINATION disk into drive %c:.\nWARNING: All data on this disk will be erased.\n%sContinue?"),'A'+w->drive,w->drive==w->source ? _("Remove the source disk first.\n") : "");
            du_message(a->ui,D_COPY_CONFIRM,_("Confirm Copy Disk"),text,DU_DLG_ICON_WARNING,yes_no,2,1,1);
        }
        break;
    case D_COPY_CONFIRM:
        if (!e->index) (void)disk_launch(a,DISK_COPY_WRITE);
        break;
    case D_CLEANUP: case D_FORMAT:
        if (e->index==0) {
            char text[240];
            snprintf(text,sizeof(text),e->id==D_FORMAT ? (w->system_only ? _("Copy unified CiukiDOS system files to drive %c:?\nExisting system files will be replaced; other files are kept.") : _("WARNING: Formatting will erase ALL data on drive %c:.\nContinue?")) :
                _("Permanently delete the selected files from drive %c:?\nYou cannot undo this operation."),'A'+w->drive);
            du_message(a->ui,e->id==D_FORMAT ? D_FORMAT_CONFIRM : D_CLEAN_CONFIRM,e->id==D_FORMAT ? _("Confirm Format") : _("Disk Cleanup"),text,DU_DLG_ICON_WARNING,yes_no,2,1,1);
        }
        break;
    case D_FORMAT_CONFIRM: case D_CLEAN_CONFIRM:
        if (!e->index) (void)disk_launch(a,e->id==D_FORMAT_CONFIRM ? DISK_FORMAT_RUN : DISK_CLEAN_RUN);
        break;
    case D_LOW_DISK:
        if (!e->index) { a->disk_drive=(int)w->drive; a->disk_pending=1; }
        break;
    default: break;
    }
    if (!w->started && e->id!=D_COPY_SOURCE && e->id!=D_COPY_DEST) { free(w->image_data); w->image_data=NULL; }
    if (!w->started && (e->id==D_COPY_SOURCE || e->id==D_COPY_DEST) && e->index!=0) { free(w->image_data); w->image_data=NULL; }
    return 1;
}
static void disk_allocation_completed(struct files_app *a)
{
    if (a->global_resource_warnings) return;
    int drive=fm_volume(a->job.destination);
    if (drive>='A' && drive<='Z' && a->media_space) { a->disk_drive=drive-'A'; a->disk_pending=3; }
}
static void disk_service(struct files_app *a)
{
    maintenance_service(a);
    if (a->disk_tool_request && !a->reading && !a->loading && !a->job_active && !du_dialog_id(a->ui) && !files_disk_busy(a)) {
        int tool=a->disk_tool_request; a->disk_tool_request=0;
        if (tool>=FM_TOOL_DEFRAG && tool<=FM_TOOL_BACKUP) {
            if (a->disk_tool_drive>=2 && a->disk_tool_drive<26) disk_tool_queue(a,tool,(unsigned)a->disk_tool_drive);
            else disk_tool_choose(a,tool);
        }
    }
    /* fx-win16beta round 3: --format=X: (SHELL.400 SHFormatDrive) opens the Format dialog of that drive once the
     * window's first listing has read the media state. A drive the dialog refuses (C:, a fixed or optical drive, a
     * letter without a drive) answers SHFMT_NOFORMAT, "the drive cannot be formatted" (Microsoft Learn,
     * SHFormatDrive). */
    if (a->format_request && !a->reading && !a->loading && !a->job_active && !du_dialog_id(a->ui) && !files_disk_busy(a) && !a->disk_pending) {
        a->format_request=0;
        int e=files_disk_open(a,(unsigned)a->format_drive,1);
        if (e) a->format_result=e==-EINVAL || e==-EOPNOTSUPP ? FM_FORMAT_NOFORMAT : FM_FORMAT_ERROR;
    }
    struct files_disk *w=a->disk;
    if (w && w->started) {
        pthread_mutex_lock(&w->lock); int done=w->done,error=w->error; struct fm_cleanup_progress view=w->view; struct bk_result backup=w->backup_result; pthread_mutex_unlock(&w->lock);
        if (!done) {
            int system=__atomic_load_n(&w->system_committing,__ATOMIC_ACQUIRE);
            if (w->mode==DISK_FORMAT_RUN && system && du_dialog_id(a->ui)==D_DISK_PROGRESS) {
                du_progress(a->ui,D_DISK_PROGRESS,_("Format"),_("Preparing and installing unified CiukiDOS system files..."),0,0);
                a->ui->dialog.items[0].disabled=1;
            } else if (w->mode==DISK_FORMAT_RUN && w->format_status && du_dialog_id(a->ui)==D_DISK_PROGRESS) {
                struct ciuki_media_format_status status={.version=CIUKI_MEDIA_VERSION,.size=sizeof(status),.drive=w->drive,.generation=w->format.generation};
                int cancel=__atomic_load_n(&w->cancel,__ATOMIC_ACQUIRE);
                int e=w->format_status(cancel,&status);
                if (e==-EBUSY && cancel) e=w->format_status(0,&status);
                if (!e) {
                    static const char *const phases[]={N_("Preparing disk"),N_("Formatting tracks"),N_("Checking disk surface"),N_("Creating filesystem"),N_("Publishing filesystem")};
                    char text[240];
                    const char *phase=status.phase<5 ? _(phases[status.phase]) : _("Formatting disk");
                    snprintf(text,sizeof(text),_("%s\n%llu of %llu sectors%s"),phase,(unsigned long long)status.completed,(unsigned long long)status.total,
                        status.state==CIUKI_FORMAT_CANCEL_REQUESTED ? _("\nCanceling...") : status.state==CIUKI_FORMAT_COMMITTING ? _("\nFinishing the filesystem publication...") : "");
                    unsigned value=status.total ? (unsigned)((status.completed<status.total ? status.completed : status.total)*1000/status.total) : 0;
                    du_progress(a->ui,D_DISK_PROGRESS,_("Format"),text,value,status.total ? 1000 : 0);
                    a->ui->dialog.items[0].disabled=status.state!=CIUKI_FORMAT_RUNNING;
                }
            }
            if (w->mode==DISK_BACKUP_RUN && du_dialog_id(a->ui)==D_DISK_PROGRESS) {
                char text[200], processed[32]; group(processed,sizeof(processed),backup.bytes);   /* fx-winunits2: grouped, as Windows prints exact byte counts */
                snprintf(text,sizeof(text),_("Files: %u    Folders: %u    Skipped: %u\nProcessed: %s bytes"),backup.files,backup.folders,backup.skipped,processed);
                if (strcmp(a->ui->dialog.text,text)) { snprintf(a->ui->dialog.text,sizeof(a->ui->dialog.text),"%s",text); du_invalidate(a->ui,a->ui->dialog.box); }
            }
            if (w->mode==DISK_CLEAN_RUN && du_dialog_id(a->ui)==D_DISK_PROGRESS) {
                char text[200], freed[32]; files_size_text(freed,sizeof(freed),view.bytes);   /* fx-winunits2: StrFormatByteSize, as Disk Cleanup's own sizes */
                snprintf(text,sizeof(text),_("Deleted %u file(s), %s.\nSkipped: %u    Errors: %u"),view.items,freed,view.skipped,view.errors);
                if (strcmp(a->ui->dialog.text,text)) { snprintf(a->ui->dialog.text,sizeof(a->ui->dialog.text),"%s",text); du_invalidate(a->ui,a->ui->dialog.box); }
            }
            return;
        }
        pthread_join(w->thread,NULL); w->started=0;
        /* fx-win16beta round 3: the outcome --format=X: reports (FM_FORMAT_*): a completed format, a cancelled one, a
         * failure, or a disk no format fits; a query that succeeds leaves the choice to the dialog that follows. */
        if (w->mode==DISK_FORMAT_RUN) a->format_result=!error ? FM_FORMAT_DONE : error==-ECANCELED ? FM_FORMAT_CANCEL : FM_FORMAT_ERROR;
        else if (w->mode==DISK_FORMAT_QUERY && (error || !w->format.supported_filesystems))
            a->format_result=error==-ECANCELED ? FM_FORMAT_CANCEL : error ? FM_FORMAT_ERROR : FM_FORMAT_NOFORMAT;
        if (w->mode==DISK_COPY_WRITE || (w->mode==DISK_COPY_READ && error)) { free(w->image_data); w->image_data=NULL; }
        if (a->close_pending) { if (a->close) a->close(a); return; }
        if (w->mode!=DISK_SPACE_QUERY) du_dialog_close(a->ui);
        if (error && w->mode==DISK_SPACE_QUERY) { /* A background warning query is best effort. */ }
        else if (error && error!=-ECANCELED) error_box(a,w->mode==DISK_BACKUP_RUN ? _("Backup") : w->mode==DISK_COPY_READ || w->mode==DISK_COPY_WRITE ? _("Copy Disk") : w->mode==DISK_CLEAN_SCAN || w->mode==DISK_CLEAN_RUN ? _("Disk Cleanup") : _("Format"),_("The operation could not be completed:"),error);
        else if (w->mode==DISK_BACKUP_RUN) {
            char text[320], processed[32]; group(processed,sizeof(processed),backup.bytes);
            snprintf(text,sizeof(text),_("%s\nFiles: %u    Folders: %u    Skipped: %u\nProcessed: %s bytes"),error==-ECANCELED ? _("Backup job canceled.") : _("Backup job completed."),backup.files,backup.folders,backup.skipped,processed);
            /* fx-bc-st2: Compare and compare-after report their differences. */
            if (!error && (w->backup_mode==4 || (w->backup_compare && w->backup_mode<2))) {
                size_t used=strlen(text);
                snprintf(text+used,sizeof(text)-used,backup.different ? _("\nCompare found %u differences.") : _("\nCompare found no differences."),backup.different);
            }
            if (!error && w->backup_system && !w->backup_mode) {   /* fx-bc-st2 */
                size_t used=strlen(text);
                snprintf(text+used,sizeof(text)-used,"%s",_("\nThe System Recovery set was saved in the protected system SysBckup folder, which only the system can read."));
            }
            du_message(a->ui,D_DISK_SUMMARY,_("Backup"),text,DU_DLG_ICON_INFO,NULL,0,0,0);
        }
        else if (!error && w->mode==DISK_COPY_READ) disk_copy_destination(a);
        else if (!error && w->mode==DISK_COPY_WRITE) du_message(a->ui,D_DISK_SUMMARY,_("Copy Disk"),_("Disk copied and verified successfully."),DU_DLG_ICON_INFO,NULL,0,0,0);
        else if (!error && w->mode==DISK_CLEAN_SCAN) disk_cleanup_options(a);
        else if (!error && w->mode==DISK_FORMAT_QUERY) {
            if (!w->format.supported_filesystems) error_box(a,_("Format"),_("No FAT or exFAT format fits this disk:"),-EINVAL);
            else disk_format_options(a);
        }
        else if (!error && w->mode==DISK_SPACE_QUERY) {
            if (!(w->space.flags & CIUKI_MEDIA_SPACE_COUNTING))
                w->warning=fm_cleanup_space_warning(&a->disk_low_seen,(char)('A'+w->drive),(uint64_t)w->space.total_clusters*w->space.cluster_bytes,(uint64_t)w->space.free_clusters*w->space.cluster_bytes);
        } else if (w->mode==DISK_CLEAN_RUN || w->mode==DISK_FORMAT_RUN) {
            char text[256], amount[32], unit[32];
            /* fx-winunits2: Windows 98's Format Results group the exact byte counts */
            group(amount,sizeof(amount),(uint64_t)w->format.total_sectors*512); group(unit,sizeof(unit),w->format.cluster_bytes);
            if (w->mode==DISK_CLEAN_RUN) {
                char first[96]; first[0]=0;
                if (view.first_error) snprintf(first,sizeof(first),_("\nFirst error: %s"),ciuki_strerror(-view.first_error));
                files_size_text(amount,sizeof(amount),view.bytes);
                snprintf(text,sizeof(text),_("%s\nDeleted: %u file(s), %s\nSkipped: %u    Errors: %u%s"),view.state==FM_CLEAN_CANCELLED ? _("Disk Cleanup canceled.") : _("Disk Cleanup finished."),
                    view.items,amount,view.skipped,view.errors,first);
            }
            else if (error==-ECANCELED) snprintf(text,sizeof(text),_("Format canceled.\nCheck drive %c: before using it."),'A'+w->drive);
            else if (w->format.filesystem==CIUKI_FORMAT_FS_EXFAT)
                snprintf(text,sizeof(text),_("%s\nDrive %c:    exFAT\nCapacity: %s bytes\nAllocation unit: %s bytes\nLabel: %s"),_("Format complete."),
                         'A'+w->drive,amount,unit,w->format.long_label);
            else snprintf(text,sizeof(text),_("%s\nDrive %c:    FAT%u\nCapacity: %s bytes\nAllocation unit: %s bytes\nLabel: %.11s%s"),w->system_only ? _("System files copied and boot sector verified.") : _("Format complete."),'A'+w->drive,w->format.filesystem,amount,unit,w->format.long_label,w->system_files && !w->system_only ? _("\nCiukiDOS system files and bootstrap installed.") : "");
            du_message(a->ui,D_DISK_SUMMARY,w->mode==DISK_CLEAN_RUN ? _("Disk Cleanup") : _("Format"),text,view.errors ? DU_DLG_ICON_WARNING : DU_DLG_ICON_INFO,NULL,0,0,0);
            if (a->worker) { a->drive_labels[w->drive].valid=0; scan_submit(a,SCAN_REFRESH,NULL,0); }
        }
    }
    if (w && w->warning && !a->loading && !a->job_active && !du_dialog_id(a->ui)) {
        char text[240]; snprintf(text,sizeof(text),w->warning==FM_SPACE_FULL ? _("Drive %c: has no free disk space.\nDisk Cleanup can help free space.\nRun Disk Cleanup now?") : _("Drive %c: is running low on disk space.\nDisk Cleanup can help free space.\nRun Disk Cleanup now?"),'A'+w->drive);
        w->warning=0; du_message(a->ui,D_LOW_DISK,_("Low Disk Space"),text,DU_DLG_ICON_WARNING,yes_no,2,0,1);
    }
    if (a->disk_pending && !a->reading && !a->loading && !a->job_active && !du_dialog_id(a->ui) && !files_disk_busy(a)) {
        int pending=a->disk_pending; unsigned drive=(unsigned)a->disk_drive; a->disk_pending=0;
        int error=0;
        if (pending==4 || pending==5) error=files_maintenance_open(a,drive,pending==5);
        else if (pending==6) {
            char root[16];
            if (drive==2) strcpy(root,"/"); else snprintf(root,sizeof(root),"/mnt/%c",'a'+drive);
            error=files_backup_open(a,root,NULL,0);
        }
        else if (pending!=3) error=files_disk_open(a,drive,pending==2);
        else {
            disk_stop(a); w=calloc(1,sizeof(*w)); if (!w) return;
            int e=pthread_mutex_init(&w->lock,NULL); if (e) { free(w); return; }
            a->disk=w; w->app=a; w->drive=drive; w->space_call=a->media_space;
            (void)disk_launch(a,DISK_SPACE_QUERY);
        }
        if (error) error_box(a,_("Disk Tools"),_("The selected tool could not be opened:"),error);
    }
}
