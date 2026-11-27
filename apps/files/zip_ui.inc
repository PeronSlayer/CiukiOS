/* SPDX-License-Identifier: MIT. XF-6 read-only compressed folder shell. */
#define C_ZIP_OPEN 7465
#define C_ZIP_EXTRACT 7462
#define D_ZIP_DEST 7463
#define D_ZIP_BUSY 7464
struct files_zip_job {
    pthread_t thread;
    pthread_mutex_t lock;
    int done, error;
    struct fm_vfs fs;
    int (*extract)(const struct fm_vfs *,const char *,const char *);
    char source[FM_PATH], destination[FM_PATH];
    struct du_ui *ui;
};
static int zip_file(const char *name)
{ size_t n=strlen(name); return n>4 && !strcasecmp(name+n-4,".zip"); }
static const char *zip_message(int error)
{
    switch (error) {
    case -EACCES: return _("Encrypted ZIP files cannot be opened or extracted.");
    case -EPERM: return _("The ZIP contains an unsafe filename, a link, or conflicting entries.");
    case -ENOTSUP: return _("The ZIP uses an unsupported compression method.");
    case -ENOMEM: return _("There is not enough memory to open or extract the compressed folder.");
    case -ENOSPC: return _("There is not enough disk space to extract the compressed folder.");
    case -EFBIG: return _("The destination file system cannot store this file size.");
    case -EILSEQ: return _("The compressed (zipped) folder is invalid or corrupted.");
    case -EEXIST: return _("The destination already exists. Choose a new folder.");
    default: return _("The compressed (zipped) folder could not be read or extracted.");
    }
}
static void zip_error_box(struct files_app *a,int error)
{ error_box(a,_("Compressed (zipped) Folders"),zip_message(error),error); }
static int zip_location(char out[FM_PATH],const char *archive)
{
    if (strchr(archive,'|')) return -EINVAL;
    int n=snprintf(out,FM_PATH,"zip:%s|",archive);
    return n<0 || n>=FM_PATH ? -ENAMETOOLONG : 0;
}
static void zip_open_folder(struct files_app *a,const char *path)
{
    char location[FM_PATH]; int error=zip_location(location,path);
    if (!error) error=files_navigate(a,location);
    if (error) zip_error_box(a,error);
}
static int ns_zip_claims(void *ctx,const char *path,int *augment)
{
    struct files_app *a=ctx; *augment=0;
    return a->zip_list && !strncmp(path,"zip:/",5) && strchr(path+4,'|');
}
static int ns_zip_list(void *ctx,const char *path,const struct fm_vfs *fs,fm_shell_emit emit,void *out)
{
    (void)fs; struct files_app *a=ctx;
    return a->zip_list ? a->zip_list(path,emit,out) : -ENOTSUP;
}
static int ns_zip_parent(void *ctx,const char *path,char out[FM_PATH])
{
    (void)ctx;
    if (strncmp(path,"zip:/",5)) return -ENOENT;
    const char *sep=strchr(path+4,'|'); if (!sep) return -EINVAL;
    if (!sep[1]) {
        char archive[FM_PATH]; size_t n=(size_t)(sep-path-4);
        memcpy(archive,path+4,n); archive[n]=0; return fm_parent(out,archive);
    }
    snprintf(out,FM_PATH,"%s",path); size_t n=strlen(out);
    if (n && out[n-1]=='/') out[--n]=0;
    while (n>(size_t)(sep-path+1) && out[n-1]!='/') n--;
    out[n]=0; return 0;
}
static void zip_extract_dialog(struct files_app *a)
{
    if (!a->zip_extract || a->zip_job || a->loading) return;
    const char *sep=!strncmp(a->model.path,"zip:/",5) ? strchr(a->model.path+4,'|') : NULL;
    if (sep) {
        size_t n=(size_t)(sep-a->model.path-4); memcpy(a->zip_source,a->model.path+4,n); a->zip_source[n]=0;
    } else if (a->model.active>=a->model.count || !zip_file(a->model.entries[a->model.active].name) ||
               fm_entry_path(&a->model,a->model.active,a->zip_source)) return;
    char destination[FM_PATH]; snprintf(destination,sizeof(destination),"%s",a->zip_source);
    size_t n=strlen(destination); if (n>4 && zip_file(destination)) destination[n-4]=0;
    char shown[FM_PATH]; int error=fm_display_path(shown,destination);
    if (error || strlen(shown)>=DU_TEXT_MAX) { zip_error_box(a,error ? error : -ENAMETOOLONG); return; }
    du_input_box(a->ui,D_ZIP_DEST,_("Extract All..."),_("Select a new destination folder for the extracted files:"),shown);
}
static void *zip_extract_thread(void *ctx)
{
    struct files_zip_job *j=ctx; int error=j->extract(&j->fs,j->source,j->destination);
    pthread_mutex_lock(&j->lock); j->error=error; j->done=1; pthread_mutex_unlock(&j->lock);
    du_wake(j->ui); return NULL;
}
static void zip_poll(struct files_app *a)
{
    struct files_zip_job *j=a->zip_job; if (!j) return;
    pthread_mutex_lock(&j->lock); int done=j->done,error=j->error; pthread_mutex_unlock(&j->lock);
    if (!done) return;
    pthread_join(j->thread,NULL); pthread_mutex_destroy(&j->lock); a->zip_job=NULL;
    if (du_dialog_id(a->ui)==D_ZIP_BUSY) du_dialog_close(a->ui);
    if (error) zip_error_box(a,error); else { folder_cache_clear(a); (void)files_navigate(a,j->destination); }
    free(j);
}
static int zip_dialog_result(struct files_app *a,const struct du_event *e)
{
    if (e->id!=D_ZIP_DEST) return 0;
    if (e->index || !e->text || !e->text[0]) return 1;
    struct files_zip_job *j=calloc(1,sizeof(*j)); if (!j) { zip_error_box(a,-ENOMEM); return 1; }
    int error=fm_posix_path(j->destination,e->text);
    if (!error && (!j->destination[0] || fm_is_namespace(j->destination) || fm_is_recycle(j->destination))) error=-EINVAL;
    if (!error) {
        j->fs=a->model.fs; j->extract=a->zip_extract; j->ui=a->ui;
        snprintf(j->source,sizeof(j->source),"%s",a->zip_source);
        int rc=pthread_mutex_init(&j->lock,NULL); if (rc) error=-rc;
        else { rc=pthread_create(&j->thread,NULL,zip_extract_thread,j); if (rc) { pthread_mutex_destroy(&j->lock); error=-rc; } }
    }
    if (error) { free(j); zip_error_box(a,error); return 1; }
    a->zip_job=j;
    du_message(a->ui,D_ZIP_BUSY,_("Extract All..."),_("Extracting files..."),DU_DLG_ICON_INFO,NULL,0,0,0);
    return 1;
}
