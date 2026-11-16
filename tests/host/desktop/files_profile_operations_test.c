/* SPDX-License-Identifier: MIT -- Files' actual commands and inline editor in
 * the console user's profile. Kernel permissions are covered by H04 separately. */
#include "replay_base.h"
#include "fake_vfs.h"
#include "../../../apps/files/app.h"
#include "../../../apps/files/operations.h"
#include <assert.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include "files_wait.h"
static struct files_app app;
static struct du_ui ui;
static uint32_t pixels[760*520];
static int injected,injected_path;
static int (*mkdir_real)(void *,const char *);
static int mkdir_fault(void *ctx,const char *path) { return injected ? -injected : mkdir_real(ctx,path); }
static int physical(void *ctx,const char *path,char *out)
{ (void)ctx;if(injected_path)return -injected_path;snprintf(out,FM_PATH,"%s",path);return 0; }
static uint32_t registry_denied(const void *a,uint32_t b,void *c,uint32_t d,uint32_t *used)
{ (void)a;(void)b;(void)c;(void)d;*used=0;return 5; }
static void activate(int id)
{ struct du_event e={.type=DU_EV_ACTIVATE,.id=id};files_event(&ui,&e,&app); }
static void key(unsigned code)
{ struct ciuki_input_event e={.type=CIUKI_INPUT_KEY,.code=code,.value=1};du_input(&ui,&e);e.value=0;du_input(&ui,&e);files_test_wait(&app); }
static int find(const char *name)
{ for(unsigned i=0;i<app.model.count;i++)if(!strcmp(app.model.entries[i].name,name))return (int)i;return -1; }
int main(int argc,char **argv)
{
    assert(argc==2);const char *root=!strcmp(argv[1],"admin")?"/Windows/Profiles/u000003e8":"/Windows/Profiles/u000003e9";
    char home[FM_PATH],settings[FM_PATH],path[FM_PATH];
    snprintf(home,sizeof(home),"%s/Documents",root);snprintf(settings,sizeof(settings),"%s/Settings/desktop.cfg",root);
    assert(!setenv("CIUKI_PROFILE","CiukiUser",1) && !setenv("HOME",home,1));
    assert(!setenv("USERPROFILE",root,1) && !setenv("CIUKI_PROFILE_SETTINGS",settings,1));
    fake_reset();fake_create("/Windows",FM_DIR);fake_create("/Windows/Profiles",FM_DIR);
    fake_create(root,FM_DIR);fake_create(home,FM_DIR);snprintf(path,sizeof(path),"%s/Settings",root);fake_create(path,FM_DIR);
    fake_create("/Documents",FM_DIR);fake_file("/Documents/shared.txt",1,0);
    struct fm_vfs fs=fake_vfs;mkdir_real=fs.mkdir;fs.mkdir=mkdir_fault;fs.physical=physical;
    du_init(&ui,pixels,760,520);assert(!files_setup(&app,&ui,&fs,"/Documents"));
    assert(!files_navigate(&app,"/Documents"));
    activate(300);assert(!strcmp(app.model.path,home)); /* Go > Documents uses the profile. */
    activate(12);assert(find("New Folder")>=0 && app.rename_index>=0);key(DU_KEY_ESC);
    activate(12);assert(find("New Folder (2)")>=0 && app.rename_index>=0);
    du_set_text(du_get(&ui,109),"Renamed");key(DU_KEY_ENTER);assert(find("Renamed")>=0);
    key(DU_KEY_F2);assert(app.rename_index>=0);du_set_text(du_get(&ui,109),"RENAMED");key(DU_KEY_ENTER);assert(find("RENAMED")>=0);
    activate(13);assert(find("New Text Document.txt")>=0 && app.rename_index>=0);key(DU_KEY_ESC);
    key(DU_KEY_F2);du_set_text(du_get(&ui,109),"bad?.bin");key(DU_KEY_ENTER);
    assert(du_dialog_id(&ui)==202 && strstr(ui.dialog.text,"not valid")); /* no extension warning first */
    du_dialog_close(&ui);
    char long_name[769];for(unsigned i=0;i<256;i++)memcpy(long_name+i*3,"\xe4\xb8\xad",3);long_name[768]=0;
    key(DU_KEY_F2);du_set_text(du_get(&ui,109),long_name);key(DU_KEY_ENTER);
    assert(du_dialog_id(&ui)==202 && strstr(ui.dialog.text,"too long"));
    assert(find("New Text Document.txt")>=0);du_dialog_close(&ui); /* never rename to a truncated 255-character prefix */
    fm_registry_exchange=registry_denied;activate(FILES_NEW_REGISTERED);
    assert(du_dialog_id(&ui)==202 && strstr(ui.dialog.text,"Access is denied"));
    du_dialog_close(&ui);fm_registry_exchange=NULL; /* denial is not an empty template list */
    const int selection_actions[]={8,7,309}; /* Properties, Delete, Shift+Delete */
    for(unsigned i=0;i<sizeof(selection_actions)/sizeof(*selection_actions);i++) {
        injected_path=EACCES;activate(selection_actions[i]);
        assert(du_dialog_id(&ui)==202 && strstr(ui.dialog.text,"Access is denied"));
        assert(!strstr(ui.dialog.text,"memory"));du_dialog_close(&ui);injected_path=0;
    }
    const int causes[]={EACCES,EROFS,ENOSPC,EEXIST};
    const char *reasons[]={"Access is denied","read-only","free disk space","already exists"};
    for(unsigned i=0;i<4;i++) {
        injected=causes[i];activate(12);assert(du_dialog_id(&ui)==(i<3 ? 261 : 202) && strstr(ui.dialog.text,reasons[i]));
        assert(!strstr(ui.dialog.text,"I/O error"));key(DU_KEY_ESC);
    }
    injected=0;files_destroy(&app);fake_reset();fake_assert_clean();
    puts("PASS fx-filesops profile UI: Documents destination, New Folder/(2), immediate inline rename, F2/case-only, text document, invalid-before-extension and precise failure dialogs");return 0;
}
