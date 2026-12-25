/* SPDX-License-Identifier: MIT. XF-6 actual reader, controller and frames. */
#include "replay_base.h"
#include "fake_vfs.h"
#include "../../../apps/files/app.h"
#include "../../../apps/files/zip.h"
#include "../../../apps/w32srv/registry.h"
#include "../../../apps/files/l10n.h"
#include <assert.h>
#include <pthread.h>
#include "files_wait.h"
static struct wr_server registry;
static uint32_t exchange(const void *in,uint32_t n,void *out,uint32_t cap,uint32_t *used)
{ size_t count=0; uint32_t e=wr_dispatch(&registry,42,in,n,out,cap,&count); *used=(uint32_t)count; return e; }
static unsigned launches;
static int external_open(struct files_app *a,const char *path)
{
    struct desk_launch_record record;
    assert(!fm_launch_resolve(&a->model.fs,path,NULL,&record));
    assert(!strcmp(record.target,"/Program Files/WinRAR/WinRAR.exe"));
    assert(!strcmp(record.arguments,"\"C:\\installer.zip\"")); launches++;   /* fx-openwith: the Win32 path WinRAR is given */ return 0;
}
static struct files_app app;
static struct du_ui ui;
static uint32_t pixels[760*520];
static const char *frames;
static void frame(const char *name)
{
    du_render(&ui);
    uint32_t *old=malloc(sizeof(pixels)); assert(old); memcpy(old,pixels,sizeof(pixels));
    ui.dirty=1; du_render(&ui); assert(!memcmp(old,pixels,sizeof(pixels))); free(old);
    char path[FM_PATH]; snprintf(path,sizeof(path),"%s/%s.xrgb",frames,name);
    FILE *f=fopen(path,"wb"); assert(f); assert(fwrite(pixels,1,sizeof(pixels),f)==sizeof(pixels)); fclose(f);
    snprintf(path,sizeof(path),"%s/%s.size",frames,name); f=fopen(path,"w"); assert(f); fputs("760 520\n",f); fclose(f);
}
static void event(int type,int id,int index,const char *text)
{
    struct du_event e={.type=type,.id=id,.index=index,.text=text}; files_event(&ui,&e,&app);
}
static int find(const char *name)
{ for (unsigned i=0;i<app.model.count;i++) if (!strcmp(app.model.entries[i].name,name)) return (int)i; return -1; }
static const char *fixture;
struct mapped_emit { fm_shell_emit emit; void *ctx; const char *location; };
static int mapped_emit(void *ctx,const struct fm_shell_item *item)
{
    struct mapped_emit *m=ctx; struct fm_shell_item *copy=malloc(sizeof(*copy)); assert(copy); *copy=*item;
    if (copy->target[0]) {
        const char *sep=strchr(item->target,'|'),*original=strchr(m->location,'|'); assert(sep && original);
        snprintf(copy->target,sizeof(copy->target),"%.*s|%s",(int)(original-m->location),m->location,sep+1);
    }
    int error=m->emit(m->ctx,copy); free(copy); return error;
}
static int mapped_list(const char *location,fm_shell_emit emit,void *ctx)
{
    char archive[FM_PATH],mapped[FM_PATH]; const char *prefix;
    int error=files_zip_parts(location,archive,&prefix); if (error) return error;
    int n=snprintf(mapped,sizeof(mapped),"zip:%s/%s|%s",fixture,fm_basename(archive),prefix); assert(n>0 && n<FM_PATH);
    struct mapped_emit m={emit,ctx,location}; return files_zip_list(mapped,mapped_emit,&m);
}
static int mapped_extract(const struct fm_vfs *fs,const char *archive,const char *destination,const struct files_zip_progress *progress)
{
    char path[FM_PATH]; assert(!fm_join(path,fixture,fm_basename(archive)));
    return files_zip_extract_progress(fs,path,destination,progress);
}
int main(int argc,char **argv)
{
    assert(argc==3); frames=argv[1]; fixture=argv[2]; const char *folder="/";
    struct wr_io io; wr_posix_io(&io,fixture); assert(wr_init(&registry,&io,0)); fm_registry_exchange=exchange;
    fake_image_tree();
    const char *names[]={"installer.zip","encrypted.zip","truncated.zip","traversal.zip","zip64.zip"};
    for (unsigned i=0;i<5;i++) { char path[FM_PATH]; assert(!fm_join(path,folder,names[i])); assert(fake_file(path,1,0)>=0); }
    app.zip_list=mapped_list; app.zip_extract=mapped_extract;
    du_init(&ui,pixels,760,520); assert(!files_setup(&app,&ui,&fake_vfs,folder));
    event(DU_EV_OPEN,107,find("installer.zip"),NULL);
    assert(fm_is_namespace(app.model.path)); assert(app.model.count==3);
    assert(find("DATA")>=0 && find("SETUP.EXE")>=0 && find("readme.txt")>=0);
    frame("zip-folder");
    assert(fm_entry_path(&app.model,(unsigned)find("SETUP.EXE"),(char[FM_PATH]){0})==-EPERM);
    assert(du_get(&ui,4)->disabled && du_get(&ui,6)->disabled && du_get(&ui,7)->disabled);
    event(DU_EV_OPEN,107,find("SETUP.EXE"),NULL); assert(du_dialog_id(&ui)==204);
    frame("zip-readonly"); du_dialog_close(&ui);
    event(DU_EV_OPEN,107,find("DATA"),NULL); assert(app.model.count==1 && find("payload.txt")>=0);
    frame("zip-subfolder"); event(DU_EV_ACTIVATE,3,0,NULL); assert(app.model.count==3);
    event(DU_EV_CONTEXT,107,-1,NULL); assert(ui.popup);
    int extract=0; for (unsigned i=0;i<app.popup_count;i++) if (app.popup[i].id==7462) extract=1;
    assert(extract); frame("zip-menu"); du_menu_close(&ui);
    event(DU_EV_ACTIVATE,7462,0,NULL); assert(du_dialog_id(&ui)==7463); frame("zip-extract");
    du_dialog_close(&ui); event(DU_EV_DIALOG,7463,0,"/stage");
    for (unsigned i=0;app.zip_job && i<5000;i++) {
        event(DU_EV_TICK,3,0,NULL); struct timespec pause={0,1000000}; nanosleep(&pause,NULL);
    }
    assert(!app.zip_job); files_test_wait(&app); assert(!strcmp(app.model.path,"/stage"));
    assert(fake_lookup("/stage/SETUP.EXE")>=0 && fake_lookup("/stage/DATA/payload.txt")>=0);
    frame("zip-extracted");
    /* Each refusal goes through the production asynchronous scan and UI message. */
    for (unsigned i=1;i<4;i++) {
        assert(!files_navigate(&app,folder));
        event(DU_EV_OPEN,107,find(names[i]),NULL);
        if (i==1) {   /* fx-explorerperf round 6: a protected archive opens as in Windows XP (its files are listed; Password
                       * Needed is asked when one of them is opened or extracted) */
            files_test_wait(&app); assert(du_dialog_id(&ui)!=202 && !strncmp(app.model.path,"zip:",4) && app.model.count>=1);
            frame("zip-encrypted"); continue;
        }
        assert(du_dialog_id(&ui)==202);
        frame(i==2 ? "zip-invalid" : "zip-unsafe"); du_dialog_close(&ui);
    }
    assert(!files_navigate(&app,folder)); event(DU_EV_OPEN,107,find("zip64.zip"),NULL);
    assert(app.model.count==1 && find("SETUP.EXE")>=0);
    event(DU_EV_ACTIVATE,3,0,NULL); assert(!strcmp(app.model.path,folder));
    files_open_document(&app,"/zip64.zip"); files_test_wait(&app);
    assert(app.model.count==1 && find("SETUP.EXE")>=0);
    /* Installer takeover is observed by both item opening and --open/Start Documents. */
    assert(!files_navigate(&app,folder));
    assert(!fm_registry_set(".zip","","WinRAR.ZIP"));
    assert(!fm_registry_set("WinRAR.ZIP","","Archivio WinRAR ZIP"));
    assert(!fm_registry_set("WinRAR.ZIP\\shell\\open\\command","","\"C:\\Program Files\\WinRAR\\WinRAR.exe\" \"%1\""));
    app.shell_open=external_open;
    event(DU_EV_OPEN,107,find("installer.zip"),NULL); assert(launches==1 && !strcmp(app.model.path,folder));
    files_open_document(&app,"/installer.zip"); assert(launches==2);
    app.shell_open=NULL;
    /* Explicit context choice still opens the built-in namespace. */
    fm_select_name(&app.model,"installer.zip",0);
    event(DU_EV_CONTEXT,107,find("installer.zip"),NULL);
    int compressed=0; for (unsigned i=0;i<app.popup_count;i++) if(app.popup[i].id==7465) compressed=1;
    assert(compressed); frame("zip-thirdparty-menu"); du_menu_close(&ui);
    event(DU_EV_ACTIVATE,7465,0,NULL); files_test_wait(&app); assert(fm_is_namespace(app.model.path));
    assert(!files_navigate(&app,folder));
    fm_select_name(&app.model,"installer.zip",0);
    event(DU_EV_ACTIVATE,FILES_OPEN_WITH,0,NULL);
    assert(du_dialog_id(&ui)==242);
    struct du_widget *list=&ui.dialog.items[6];
    assert(list->count && !strcmp(list->items[0].text[0],_("Compressed (zipped) Folders")));
    struct du_event choice={.type=DU_EV_SELECT,.id=list->id,.index=0};
    ui.dialog.changed(&ui,&choice,ui.dialog.sheet_ctx);
    assert(!strcmp(ui.dialog.items[3].text,_("Compressed (zipped) Folders")));
    frame("zip-open-with");
    ui.dialog.items[4].value=1;
    assert(!ui.dialog.accept(&ui,0,ui.dialog.accept_ctx));
    du_dialog_close(&ui); files_test_wait(&app); assert(fm_is_namespace(app.model.path));
    char cls[64]; assert(!fm_registry_get(".zip","",cls,sizeof(cls)) && !strcmp(cls,"CompressedFolder"));
    files_destroy(&app); fm_registry_exchange=NULL; wr_destroy(&registry); fake_assert_clean(); puts("PASS XF-6 ZIP UI, navigation, extraction and refusals"); return 0;
}
