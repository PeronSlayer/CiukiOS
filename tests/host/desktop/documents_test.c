/* SPDX-License-Identifier: MIT -- stable profile and redirected document location. */
#include "../../../apps/desktop/documents.h"
#include "../../../apps/files/app.h"
#include <dirent.h>
#include <assert.h>
static void key(struct du_ui *u,int code)
{
    struct ciuki_input_event e={.type=CIUKI_INPUT_KEY,.code=code,.value=1};
    du_input(u,&e); e.value=0; du_input(u,&e);
}
static int list(void *ctx,const char *path,unsigned flags,fm_emit emit,void *arg)
{
    (void)ctx; (void)flags; DIR *d=opendir(path); if (!d) return -errno;
    struct dirent *e; int result=0;
    while ((e=readdir(d))) {
        char full[DU_TEXT_MAX]; struct stat st;
        if (!strcmp(e->d_name,".") || !strcmp(e->d_name,"..")) continue;
        if (snprintf(full,sizeof(full),"%s/%s",path,e->d_name)>=(int)sizeof(full) || stat(full,&st)) continue;
        struct fm_meta meta={.type=S_ISDIR(st.st_mode) ? FM_DIR : FM_FILE};
        result=emit(e->d_name,&meta,arg); if (result) break;
    }
    closedir(d); return result;
}
int main(int argc,char **argv)
{
    assert(argc==2); (void)argv; char scratch[]="/tmp/ciuki-docs-XXXXXX"; assert(mkdtemp(scratch));
    extern int unlink(const char *); extern int rmdir(const char *);
    char settings[512],home[512],target[512],record[512];
    snprintf(settings,sizeof(settings),"%s/desktop.cfg",scratch);
    snprintf(home,sizeof(home),"%s/home",scratch);
    snprintf(target,sizeof(target),"%s/redirected",scratch);
    assert(!mkdir(home,0700) && !mkdir(target,0700));
    assert(!setenv("CIUKI_SETTINGS",settings,1) && !setenv("CIUKI_PROFILE","test",1) && !setenv("HOME",home,1));
    assert(!strcmp(profile_documents((char[161]){0}),home));
    assert(documents_set("relative")==-EINVAL && documents_set(settings)==-ENOENT);
    assert(!documents_set(target) && !strcmp(profile_documents((char[161]){0}),target) && !strcmp(profile_home(),home));
    static struct du_ui ui; static uint32_t pixels[640*480];
    du_init(&ui,pixels,640,480);
    struct du_file_options options={0}; assert(!du_file_open(&ui,1,&options));
    assert(!strcmp(ui.dialog.folder,target)); du_dialog_close(&ui);
    options.folder=home; assert(!du_file_open(&ui,1,&options)); assert(!strcmp(ui.dialog.folder,target)); du_dialog_close(&ui);
    options.folder=scratch; assert(!du_file_open(&ui,1,&options)); assert(!strcmp(ui.dialog.folder,scratch)); du_dialog_close(&ui);
    struct files_app *app=calloc(1,sizeof(*app)); assert(app); app->ui=&ui; app->model.fs.list=list;
    ui.event=files_event; ui.user=app;
    files_documents_properties(app); assert(ui.dialog.id==248);
    du_set_text(&ui.dialog.items[4],"/does-not-exist-fx-gaps-b"); ui.dialog.focus=4; key(&ui,DU_KEY_ENTER);
    /* fx-nestdlg: the error is a message box owned by My Documents Properties, which stays below it. */
    assert(ui.dialog.kind==DU_DLG_MESSAGE && du_dialog_depth(&ui)==1 && du_dialog_level(&ui,0)->id==248 && strstr(ui.dialog.text,"document folder"));
    key(&ui,DU_KEY_ENTER);
    assert(ui.dialog.id==248 && !du_dialog_depth(&ui) && ui.dialog.focus==4 && !strcmp(profile_documents((char[161]){0}),target));
    ui.dialog.focus=5; key(&ui,DU_KEY_ENTER); assert(ui.dialog.kind==DU_DLG_FOLDER);
    for (unsigned i=0;i<ui.dialog.count;i++) if (ui.dialog.items[i].id==-10603) {
        du_set_text(&ui.dialog.items[i],home); ui.dialog.focus=(int)i;
    }
    key(&ui,DU_KEY_ENTER); assert(ui.dialog.id==248 && !strcmp(ui.dialog.items[4].text,home));
    key(&ui,DU_KEY_ESC); assert(!strcmp(profile_documents((char[161]){0}),target));
    files_documents_properties(app); du_set_text(&ui.dialog.items[4],home); ui.dialog.focus=4; key(&ui,DU_KEY_ENTER);
    assert(!ui.dialog.kind && !app->job_active && !strcmp(profile_documents((char[161]){0}),home));
    files_destroy(app); free(app);
    assert(!documents_record(record,sizeof(record)));
    FILE *f=fopen(record,"wb"); assert(f); assert(fputs("bad record\n",f)>=0); assert(!fclose(f));
    assert(!strcmp(profile_documents((char[161]){0}),home));
    assert(!unlink(record) && !rmdir(target) && !rmdir(home) && !rmdir(scratch));
    puts("PASS S02: redirected default Open/Save location, explicit folder, stable HOME, persisted record, invalid destination and corrupt-record fallback");
    return 0;
}
