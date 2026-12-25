/* Real Files controller/toolkit, worker ownership and password rendering.
 * SPDX-License-Identifier: MIT */
#include "present_stub.h"
#include "replay_base.h"
#include "fake_vfs.h"
#include "../../../apps/files/app.h"
#include <assert.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "files_wait.h"
int du_edit_key(struct du_ui *,struct du_widget *,unsigned);
static struct files_app app;
static struct du_ui ui;
static uint32_t pixels[760*520],masked[760*520];
static pthread_t ui_thread;
static unsigned actions,lookups;
static int unlocked,unlocked_unc;
static int filtered_stat(void *ctx,const char *path,struct fm_meta *m)
{
    if(!strncmp(path,"/mnt/y",6)&&!unlocked)return -EACCES;
    if(!strncmp(path,"//server/locked",15)&&!unlocked_unc)return -EACCES;
    return fake_vfs.stat_path(ctx,path,m);
}
static int action(struct files_network_request *q)
{
    assert(!pthread_equal(pthread_self(),ui_thread));
    if(q->query && !strncmp(q->unc,"//",2)) {
        /* fx-bc-nw3: fm_network_action's unmapped-UNC answer. */
        assert(!strcmp(q->unc,"//server/locked/dir"));lookups++;strcpy(q->retry,q->unc);
        strcpy(q->unc,"\\\\server\\locked");q->drive[0]=0;q->remember=1;q->device_less=1;return 0;
    }
    if(q->query) {
        assert(!strcmp(q->unc,"/mnt/y/folder"));lookups++;strcpy(q->retry,q->unc);
        strcpy(q->drive,"Y:");strcpy(q->unc,"\\\\server\\share");strcpy(q->user,"User");
        q->remember=1;q->reconnect=1;return 0;
    }
    actions++;
    if(q->device_less) {
        assert(!q->drive[0]&&!strcmp(q->unc,"\\\\server\\locked")&&!strcmp(q->retry,"//server/locked/dir")&&q->remember);
        if(strcmp(q->password,"secret"))return -EACCES;
        unlocked_unc=1;return 0;
    }
    if(q->reconnect) {
        assert(!strcmp(q->drive,"Y:")&&!strcmp(q->retry,"/mnt/y/folder"));
        if(strcmp(q->password,"secret"))return -EACCES;
        unlocked=1;return 0;
    }
    assert(!strcmp(q->drive,"Z:"));
    if(!q->disconnect) {
        assert(!strcmp(q->unc,"\\\\server\\share"));assert(!strcmp(q->user,"User"));assert(!strcmp(q->password,"secret"));assert(q->remember);
        assert(fake_create("/mnt/z",FM_DIR)>=0);
    }
    return q->disconnect?-EBUSY:0;
}
static void activate(int id)
{ struct du_event e={.type=DU_EV_ACTIVATE,.id=id};files_event(&ui,&e,&app); }
static void frame(const char *directory,const char *name)
{
    ui.dirty=1;du_render(&ui);char path[1200];snprintf(path,sizeof(path),"%s/%s.xrgb",directory,name);
    FILE *f=fopen(path,"wb");assert(f);assert(fwrite(pixels,1,sizeof(pixels),f)==sizeof(pixels));assert(!fclose(f));
}
static void key(unsigned code)
{
    struct ciuki_input_event e={.type=CIUKI_INPUT_KEY,.code=code,.value=1,.monotonic_ns=ui.now+10000000};du_input(&ui,&e);e.value=0;du_input(&ui,&e);files_test_wait(&app);
}
int main(int argc,char **argv)
{
    assert(argc==2);setvbuf(stdout,NULL,_IONBF,0);ui_thread=pthread_self();
    fake_image_tree();fake_create("/mnt",FM_DIR);fake_create("/system/settings",FM_DIR);
    struct fm_vfs filtered=fake_vfs;filtered.stat_path=filtered_stat;
    du_init(&ui,pixels,760,520);app.network_action=action;assert(!files_setup(&app,&ui,&filtered,FM_COMPUTER));assert(!files_navigate(&app,FM_COMPUTER));
    char path[FM_PATH];
    assert(!fm_posix_path(path,"\\\\server\\share\\folder"));assert(!strcmp(path,"//server/share/folder"));
    assert(!fm_display_path(path,path)&&!strcmp(path,"\\\\server\\share\\folder"));
    assert(!fm_parent(path,"//server/share")&&!strcmp(path,"//server/share"));assert(fm_drive_root(path));
    /* fx-explorer: \\\\server alone is the server whose shares Explorer lists. */
    assert(!fm_posix_path(path,"\\\\server") && !strcmp(path,"//server") && fm_posix_path(path,"//server/")==0);
    fake_create("//server/share",FM_DIR);fake_create("//server/share/folder",FM_DIR);
    assert(!fm_canonical(&fake_vfs,"//server/share/folder/..",path)&&!strcmp(path,"//server/share"));
    assert(fm_canonical(&fake_vfs,"//server/share/../escape",path)==-EACCES);
    activate(750);assert(du_dialog_id(&ui)==752);assert(ui.dialog.items[7].secret);
    du_set_text(&ui.dialog.items[5],"\\\\server\\share");du_set_text(&ui.dialog.items[6],"User");du_set_text(&ui.dialog.items[7],"secret");ui.dialog.items[9].value=1;
    frame(argv[1],"network-map");memcpy(masked,pixels,sizeof(pixels));
    du_set_text(&ui.dialog.items[7],"xxxxxx");frame(argv[1],"network-mask-equivalent");assert(!memcmp(masked,pixels,sizeof(pixels)));
    du_set_text(&ui.dialog.items[7],"secret");
    /* Keyboard copy/cut and Undo never export the secret. */
    struct du_widget *w=&ui.dialog.items[7];w->anchor=0;w->cursor=6;du_clipboard_set("sentinel");ui.modifiers=DU_CTRL;
    assert(du_edit_key(&ui,w,0x2e));assert(!strcmp(du_clipboard_get(),"sentinel"));assert(du_edit_key(&ui,w,0x2d));assert(!strcmp(w->text,"secret"));assert(ui.undo.w!=w);ui.modifiers=0;
    ui.dialog.focus=0;key(DU_KEY_ENTER);assert(actions==1&&!app.network.password[0]);assert(!strcmp(app.model.path,"/mnt/z"));
    activate(751);assert(du_dialog_id(&ui)==752);frame(argv[1],"network-disconnect");
    ui.dialog.focus=0;key(DU_KEY_ENTER);assert(actions==2&&du_dialog_id(&ui)==202);frame(argv[1],"network-busy");key(DU_KEY_ESC);
    activate(750);du_set_text(&ui.dialog.items[4],"C:");ui.dialog.focus=0;key(DU_KEY_ENTER);
    /* fx-nestdlg: the error is a warning box owned by Map Network Drive,
     * which stays below it with the fields as typed; no request is sent. */
    assert(ui.dialog.kind==DU_DLG_MESSAGE&&du_dialog_depth(&ui)==1&&du_dialog_level(&ui,0)->id==752&&actions==2);
    assert(strstr(ui.dialog.text,"D: to Z:"));
    frame(argv[1],"network-invalid-drive");key(DU_KEY_ESC);
    assert(du_dialog_id(&ui)==752&&!du_dialog_depth(&ui)&&!strcmp(ui.dialog.items[4].text,"C:")&&actions==2);key(DU_KEY_ESC);
    fake_create("/mnt/y",FM_DIR);fake_create("/mnt/y/folder",FM_DIR);
    assert(!files_navigate(&app,"/mnt/y/folder"));files_test_wait(&app);
    assert(lookups==1&&du_dialog_id(&ui)==752&&app.network.reconnect&&!app.network.password[0]);
    assert(ui.dialog.items[4].disabled&&ui.dialog.items[6].disabled&&ui.dialog.items[9].disabled&&ui.dialog.focus==7);
    frame(argv[1],"network-reconnect");
    du_set_text(&ui.dialog.items[7],"wrong");ui.dialog.focus=0;key(DU_KEY_ENTER);
    assert(actions==3&&du_dialog_id(&ui)==752&&!app.network.password[0]&&!ui.dialog.items[7].text[0]);
    frame(argv[1],"network-password-rejected");
    du_set_text(&ui.dialog.items[7],"secret");ui.dialog.focus=0;key(DU_KEY_ENTER);
    assert(actions==4&&unlocked&&!strcmp(app.model.path,"/mnt/y/folder")&&!app.network.password[0]);
    /* fx-bc-nw3: an unmapped share asks "Enter Network Password" with "Save
     * this password in your password list", then opens the original folder. */
    fake_create("//server/locked",FM_DIR);fake_create("//server/locked/dir",FM_DIR);
    assert(!files_navigate(&app,"//server/locked/dir"));files_test_wait(&app);
    assert(lookups==2&&du_dialog_id(&ui)==752&&app.network.device_less&&!app.network.password[0]);
    assert(ui.dialog.items[4].disabled&&ui.dialog.items[5].disabled&&!ui.dialog.items[6].disabled&&!ui.dialog.items[9].disabled&&ui.dialog.items[9].value&&ui.dialog.focus==7);
    du_set_text(&ui.dialog.items[7],"secret");
    frame(argv[1],"network-unc-password");
    ui.dialog.focus=0;key(DU_KEY_ENTER);
    assert(actions==5&&unlocked_unc&&!strcmp(app.model.path,"//server/locked/dir")&&!app.network.password[0]);
    /* Round 2: desktop-dispatched DFS target prompt opens the same resource
     * dialog without first trying the namespace server again. */
    strcpy(app.network.unc,"\\\\Target\\share");app.network.device_less=1;app.network.remember=1;app.show_network_drive=3;
    assert(ui.service);ui.service(&ui,&app);
    assert(du_dialog_id(&ui)==752 && app.network.device_less && !app.show_network_drive);
    assert(!strcmp(ui.dialog.items[5].text,"\\\\Target\\share") && ui.dialog.items[7].secret && ui.dialog.items[9].value);
    key(DU_KEY_ESC);assert(!app.network.password[0] && !ui.dialog.items[7].text[0]);
    files_destroy(&app);du_release(&ui);fake_assert_clean();
    puts("PASS network UI: UNC confinement, real toolkit Map/Disconnect, worker-only provider calls, masked password, busy refusal, remembered-drive prompt/rejected password and resume of the original folder; unmapped-UNC password prompt with the password-list option");
}
