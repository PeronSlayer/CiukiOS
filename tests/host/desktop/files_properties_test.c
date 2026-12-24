/* SPDX-License-Identifier: MIT
 * G6 production model/controller/toolkit: metadata sheets and edits. */
#include "fake_vfs.h"
#include "../../../apps/files/app.h"
#include <assert.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "files_wait.h"
#undef _SC_ARG_MAX
#undef _SC_OPEN_MAX
#undef _SC_PAGESIZE
#undef _SC_THREAD_KEYS_MAX
#undef _SC_THREAD_STACK_MIN
#include <unistd.h>
#include "../../../apps/dosbox/program.h"
#include "../../../apps/files/dos_vfs.h"
#include "../../../apps/desktop/classic_schemes_data.h"   /* fx-ntfswrite round 4: tint readability */
#include "../../../apps/files/builtin_source.h"
static struct files_app app;
static struct du_ui ui;
static uint32_t pixels[760*520];
static unsigned sets, label_sets;
static int refuse, counting, expect_worker, compressible;
static uint32_t volume_total=100,volume_free=75,volume_cluster=4096;
static pthread_t main_thread;
static char label[FILES_LABEL]="CIUKIOS";
static int label_ntfs;   /* fx-ntfsbeta round 2: C: answers as an NTFS volume (32 characters) */
static int info(const char *path,struct ciuki_file_info *out)
{
    if (expect_worker) assert(!pthread_equal(main_thread,pthread_self()));
    int i=fake_lookup(path); if (i<0) return -ENOENT;
    *out=(struct ciuki_file_info){.version=1,.size=sizeof(*out),.mask=63,
        .attributes=fake_nodes[i].meta.attributes,.created=1791700000,.accessed=1791676800,
        .modified=1791700000,.file_size=fake_nodes[i].meta.size,.allocated=fake_nodes[i].meta.allocated,
        .flags=(refuse ? CIUKI_FILE_INFO_READ_ONLY_MEDIUM : 0) | (compressible ? CIUKI_FILE_INFO_COMPRESSIBLE : 0)};
    strcpy(out->short_name,"LONGNA~1.TXT"); return 0;
}
int ciuki_file_info_get(const char *path,struct ciuki_file_info *out)
{ int result=info(path,out);if(result<0){errno=-result;return -1;}return result; }
/* fx-ntfswrite round 3: the Compress attribute, applied on Files' worker
 * (never the window's thread); "Locked" refuses. Round 4: in steps (system
 * call 98, CIUKI_FILE_INFO_COMPRESSION_STEP), as the engine: a compression
 * marks the object at its first step, an uncompression clears the mark at
 * its last; a "Big" file takes BIG_STEPS steps, each one waiting while
 * step_allow is 0 (a positive value lets that many steps through, -1 all). */
#define BIG_STEPS 4u
static unsigned compressions, compression_steps;
static int step_allow=-1;
static pthread_mutex_t step_lock=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t step_cond=PTHREAD_COND_INITIALIZER;
static int compression(const char *path,struct ciuki_compression_step *st)
{
    assert(!pthread_equal(main_thread,pthread_self()) && !(st->flags & CIUKI_COMPRESSION_STEP_FORCE));
    int i=fake_lookup(path); if (i<0) return -ENOENT;
    if (strstr(path,"Locked")) return -EOPNOTSUPP;
    int on=(st->flags & CIUKI_COMPRESSION_STEP_COMPRESS)!=0, big=strstr(path,"Big")!=NULL;
    if (big) {
        pthread_mutex_lock(&step_lock);
        while (!step_allow) pthread_cond_wait(&step_cond,&step_lock);
        if (step_allow>0) step_allow--;
        pthread_mutex_unlock(&step_lock);
    }
    __atomic_add_fetch(&compression_steps,1,__ATOMIC_SEQ_CST);
    if (on) fake_nodes[i].meta.attributes|=CIUKI_ATTR_COMPRESSED;
    st->total=big ? BIG_STEPS*65536u : 0; st->position=big ? st->position+65536u : 0;
    if (big && st->position<st->total) return 0;
    if (!on) fake_nodes[i].meta.attributes&=~CIUKI_ATTR_COMPRESSED;
    st->state=CIUKI_COMPRESSION_STEP_DONE;
    __atomic_add_fetch(&compressions,1,__ATOMIC_SEQ_CST);
    return 0;
}
static void step_set(int allow)
{
    pthread_mutex_lock(&step_lock); step_allow=allow; pthread_cond_broadcast(&step_cond); pthread_mutex_unlock(&step_lock);
}
static void steps_reach(unsigned n)
{
    for (unsigned k=0;k<5000 && __atomic_load_n(&compression_steps,__ATOMIC_SEQ_CST)<n;k++) {
        struct timespec pause={.tv_sec=0,.tv_nsec=1000000}; nanosleep(&pause,NULL);
    }
    assert(__atomic_load_n(&compression_steps,__ATOMIC_SEQ_CST)>=n);
}
static void ticks(unsigned n)
{
    for (unsigned k=0;k<n;k++) {
        struct du_event tick={.type=DU_EV_TICK,.id=1}; files_event(&ui,&tick,&app);
        if (ui.service) ui.service(&ui,ui.user);
        struct timespec pause={.tv_sec=0,.tv_nsec=1000000}; nanosleep(&pause,NULL);
    }
}
static void compress_wait(void)
{
    for (unsigned k=0;k<5000 && app.compress;k++) {
        struct du_event tick={.type=DU_EV_TICK,.id=1}; files_event(&ui,&tick,&app);
        if (ui.service) ui.service(&ui,ui.user);
        struct timespec pause={.tv_sec=0,.tv_nsec=1000000}; nanosleep(&pause,NULL);
    }
    assert(!app.compress);
}
static int version_info(const char *path,char *out,size_t n)
{ if (!strstr(path,"Program.exe")) return -ENOENT; snprintf(out,n,"File version:\t1.2.3.4\nCompany:\tCiukiOS"); return 0; }
/* fx-dosfull: an MS-DOS program's Screen usage (its DOS Box profile). */
static unsigned dos_value=3,dos_sets; static char dos_path[256];
static int dos_usage(const char *path,unsigned *usage)
{
    if (expect_worker) assert(!pthread_equal(main_thread,pthread_self()));
    if (!strstr(path,"GAME.EXE")) return -ENOEXEC;
    *usage=dos_value; return 0;
}
static int set_dos_usage(const char *path,unsigned usage)
{
    assert(pthread_equal(main_thread,pthread_self()) && usage<=3);
    dos_sets++; snprintf(dos_path,sizeof(dos_path),"%s",path);
    if (refuse) return -EROFS;
    dos_value=usage; return 0;
}
/* fx-pif: the Screen page's button to the program's other PIF pages. */
static unsigned dos_settings_calls; static char dos_settings_path[256];
static int dos_settings(struct files_app *a,const char *path)
{ (void)a; dos_settings_calls++; snprintf(dos_settings_path,sizeof(dos_settings_path),"%s",path); return 0; }
static char game_settings_command[97];
static int game_settings(struct files_app *a,const char *command)
{ (void)a;snprintf(game_settings_command,sizeof(game_settings_command),"%s",command);return 0; }
static unsigned dos_updates,dos_update_game;
static int dos_update(unsigned game)
{
    assert(!pthread_equal(main_thread,pthread_self()));
    dos_updates++; dos_update_game=game; return 0;
}
static unsigned dos_restores;
static int dos_version_error;
static struct ciuki_dosvm_save_version dos_restored;
static int dos_version(unsigned op,struct ciuki_dosvm_save_version *v)
{
    assert(!pthread_equal(main_thread,pthread_self()) && v->game==5);
    if (dos_version_error) return dos_version_error;
    if (op==CIUKI_DOSVM_SAVE_RESTORE) { dos_restores++; dos_restored=*v; return 0; }
    assert(op==CIUKI_DOSVM_SAVE_VERSIONS && v->cursor<=18);
    if (v->cursor==18) { v->archive[0]=0; return 0; }
    v->cursor++; v->bytes=6144+v->cursor; v->write_date=0x5d6f;
    memset(v->base,'a',64); v->base[64]=0;
    snprintf(v->archive,sizeof(v->archive),"G5-20261115-120000-%u.BAK",v->cursor);
    return 0;
}
static uint32_t source_generation=33;
static int source_media(struct ciuki_media_state *out)
{ memset(out,0,sizeof(*out));out->generation[2]=source_generation;return 0; }
static char opened_target[FM_PATH];
static unsigned target_calls;
static int target_error;
static int target_open(struct files_app *a,const char *path)
{ (void)a;target_calls++;snprintf(opened_target,sizeof(opened_target),"%s",path);return target_error; }
static unsigned sharing_calls;
static int sharing(struct files_app *a,const char *path)
{ (void)a;assert(!strcmp(path,"/Documents/Sub"));sharing_calls++;return 0; }
static int attributes(const char *path,uint32_t bits)
{
    sets++; if (refuse) return -EROFS;
    int i=fake_lookup(path); assert(i>=0); fake_nodes[i].meta.attributes=bits; return 0;
}
static int filesystem(unsigned drive,char out[16])
{ assert(drive==2); strcpy(out,"FAT32"); return 0; }
static int space(unsigned drive,struct ciuki_media_space *s)
{ assert(drive>=2 && drive<26); *s=(struct ciuki_media_space){.cluster_bytes=volume_cluster,.total_clusters=volume_total,.free_clusters=volume_free,.flags=counting ? 1 : 0}; return 0; }
static int get_label(unsigned drive,char out[FILES_LABEL]) { assert(drive==2); strcpy(out,label); return 0; }
static int set_label(unsigned drive,const char *text)
{ assert(drive==2); label_sets++; if (strlen(text)>(label_ntfs ? 32u : 11u)) return -EINVAL; strcpy(label,text); return 0; }
static void finish_job(void)
{
    for (unsigned i=0;i<5000 && app.job_active;i++) {
        struct du_event tick={.type=DU_EV_TICK,.id=1}; files_event(&ui,&tick,&app);
        struct timespec pause={.tv_sec=0,.tv_nsec=1000000}; nanosleep(&pause,NULL);
    }
    assert(!app.job_active && ui.dialog.sheet);
}
static void sheet(const char *path) { files_test_wait(&app); expect_worker=1; files_properties_path(&app,path); finish_job(); expect_worker=0; }
static void press(unsigned key)
{
    struct ciuki_input_event e={.type=CIUKI_INPUT_KEY,.code=(int)key,.value=1};
    du_input(&ui,&e); e.value=0; du_input(&ui,&e);
}
static unsigned widget_list_options(void) { return du_get(&ui,107)->list_options; }
static void apply(void) {
    static unsigned calls; calls++;
    /* Tests set draft values directly; deliver the same change notification
     * a real checkbox/edit sends before choosing Apply. */
    struct du_event changed={.type=DU_EV_CHANGE,.id=ui.dialog.items[4].id};
    ui.dialog.changed(&ui,&changed,ui.dialog.sheet_ctx);
    int id=du_dialog_id(&ui),options=app.property_options,disabled=ui.dialog.items[2].disabled;
    ui.dialog.focus=2; press(DU_KEY_ENTER);
    int alerted=ui.dialog.kind==DU_DLG_MESSAGE && du_dialog_depth(&ui);   /* fx-nestdlg: an error box owned by the sheet */
    if (!ui.dialog.sheet && !alerted) fprintf(stderr,"Apply closed sheet: call=%u id=%d options=%d disabled=%d\n",calls,id,options,disabled);
    assert(ui.dialog.sheet || alerted);
}
/* fx-nestdlg: the sheet's error is a message box owned by it (depth 1, the
 * sheet below with its state); Enter closes it and the sheet comes back. */
static int alert(const char *needle)
{
    if (ui.dialog.kind!=DU_DLG_MESSAGE || du_dialog_depth(&ui)!=1 || !strstr(ui.dialog.text,needle)) return 0;
    unsigned below=du_dialog_level(&ui,0)->serial;
    press(DU_KEY_ENTER);
    return ui.dialog.serial==below && !du_dialog_depth(&ui) && ui.dialog.sheet;
}
static void cancel(void) { press(DU_KEY_ESC); assert(!du_dialog_id(&ui)); }
static void dump(const char *dir,const char *name)
{
    du_render(&ui); char path[1200]; snprintf(path,sizeof(path),"%s/%s.xrgb",dir,name);
    FILE *f=fopen(path,"wb"); assert(f); assert(fwrite(pixels,4,760*520,f)==760*520); fclose(f);
    snprintf(path,sizeof(path),"%s/%s.size",dir,name); f=fopen(path,"w"); assert(f); fprintf(f,"760 520"); fclose(f);
}
/* A Win98 property sheet repaints its active page only, and switching pages leaves nothing of the previous one:
 * the incremental paint of the pending damage must equal a full repaint of the same state. */
static uint32_t partial[760*520];
static void same_as_full(const char *what)
{
    du_render(&ui); memcpy(partial,pixels,sizeof(partial));
    ui.dirty=1; du_render(&ui);
    if (memcmp(partial,pixels,sizeof(partial))) { fprintf(stderr,"incremental paint differs from a full repaint: %s\n",what); abort(); }
}
static void select_page(unsigned n)
{
    ui.dialog.items[3].active=n;
    ui.dialog.changed(&ui,&(struct du_event){.type=DU_EV_SELECT},&app);
}
static void link_fixture(const char *path,const char *target,const char *args)
{
    struct desk_launch_record r={.show=1}; uint8_t bytes[DESK_LINK_BYTES];
    strcpy(r.label,"Fixture comment"); strcpy(r.target,target); strcpy(r.arguments,args);
    strcpy(r.directory,"C:\\Documents"); r.hotkey=0x645;
    unsigned n=desk_link_encode(&r,bytes,sizeof(bytes)); assert(n && !fm_write_new(&fake_vfs,path,bytes,n));
    int node=fake_lookup(path); assert(node>=0); fake_nodes[node].meta.allocated=4096; fake_nodes[node].meta.allocated_known=1;
}
static void fx_props_cases(const char *frames)
{
    files_test_wait(&app); app.dos_command_settings=game_settings;
    link_fixture("/Documents/Editor.lnk","/Documents/Long name.txt","--fixture");
    sheet("/Documents/Editor.lnk"); assert(app.property_have_link && ui.dialog.items[3].count==2);
    assert(!strcmp(app.property_general[1],"Shortcut"));
    assert(strstr(app.property_general[4],"bytes") && strstr(app.property_general[5],"bytes"));
    assert(!strcmp(ui.dialog.items[31].text,"C:\\Documents"));
    select_page(1); assert(!ui.dialog.items[13].hidden && ui.dialog.items[4].hidden);
    assert(!strcmp(ui.dialog.items[13].text,"/Documents/Long name.txt") && !strcmp(ui.dialog.items[15].text,"--fixture"));
    assert(!strcmp(ui.dialog.items[19].text,"Ctrl+Alt+E"));
    ui.dialog.focus=13;
    const int tab_slots[]={15,17,19,21,23,25,27,28,29};
    for (unsigned k=0;k<sizeof(tab_slots)/sizeof(*tab_slots);k++) { press(DU_KEY_TAB); assert(ui.dialog.focus==tab_slots[k]); }
    ui.dialog.focus=19;
    struct ciuki_input_event chord={.type=CIUKI_INPUT_KEY,.code=DU_KEY_LCTRL,.value=1};du_input(&ui,&chord);
    chord.code=DU_KEY_LALT;du_input(&ui,&chord);press(DU_KEY_F5);
    assert(ui.dialog.items[19].hotkey_capture && ui.dialog.items[19].value==0x674 && !strcmp(ui.dialog.items[19].text,"Ctrl+Alt+F5"));
    apply();assert(app.property_link_saved.hotkey==0x674);ui.dialog.focus=19;
    press(DU_KEY_LEFT);assert(ui.dialog.items[19].value==0xe25 && strstr(ui.dialog.items[19].text,"Left"));
    apply();assert(app.property_link_saved.hotkey==0xe25);ui.dialog.focus=19;
    chord.value=0;du_input(&ui,&chord);chord.code=DU_KEY_LCTRL;du_input(&ui,&chord);
    press(DU_KEY_BACKSPACE);assert(!ui.dialog.items[19].value);
    chord.code=DU_KEY_LCTRL;chord.value=1;du_input(&ui,&chord);chord.code=DU_KEY_LALT;du_input(&ui,&chord);press(0x12);
    chord.value=0;du_input(&ui,&chord);chord.code=DU_KEY_LCTRL;du_input(&ui,&chord);
    assert(ui.dialog.items[19].value==0x645);
    for(unsigned slot=13;slot<=27;slot+=2)assert(ui.dialog.items[slot].help && strlen(ui.dialog.items[slot].help)>20);
    ui.dialog.focus=13;
    chord.code=DU_KEY_LALT;chord.value=1;du_input(&ui,&chord);press(0x1f);chord.value=0;du_input(&ui,&chord);
    assert(ui.dialog.focus==17); /* Alt+S: working directory */
    ui.dialog.focus=19;chord.code=DU_KEY_LCTRL;chord.value=1;du_input(&ui,&chord);chord.code=DU_KEY_LALT;du_input(&ui,&chord);press(0x12);
    chord.value=0;du_input(&ui,&chord);chord.code=DU_KEY_LCTRL;du_input(&ui,&chord);
    /* Restore the fixture's Ctrl+Alt+E and let the folder refresh its rewrite. */
    apply();assert(app.property_link_saved.hotkey==0x645);files_test_wait(&app);
    ui.dialog.focus=13;
    dump(frames,"fx-props-shortcut");
    /* Cancel leaves every field unchanged. Apply persists all launch fields. */
    du_set_text(&ui.dialog.items[15],"--cancelled"); cancel();
    sheet("/Documents/Editor.lnk"); select_page(1); assert(!strcmp(ui.dialog.items[15].text,"--fixture"));
    du_set_text(&ui.dialog.items[15],"--edited"); du_set_text(&ui.dialog.items[23],"Edited comment");
    ui.dialog.changed(&ui,&(struct du_event){.type=DU_EV_ACTIVATE,.id=473},&app);
    apply(); assert(app.property_link_saved.show==7 && !strcmp(app.property_link_saved.arguments,"--edited"));
    assert(!strcmp(app.property_link_saved.label,"Edited comment"));
    /* Change Icon is an owned child and preserves other unsaved edits. */
    ui.dialog.changed(&ui,&(struct du_event){.type=DU_EV_ACTIVATE,.id=481},&app);
    assert(ui.dialog_depth==1 && ui.dialog.id==484);
    du_set_text(&ui.dialog.items[5],"/Documents/fixture.ico"); du_set_text(&ui.dialog.items[7],"-2");
    ui.dialog.focus=0; press(DU_KEY_ENTER);
    assert(ui.dialog.sheet && ui.dialog_depth==0 && !strcmp(ui.dialog.items[25].text,"/Documents/fixture.ico"));
    apply(); assert(app.property_link_saved.icon_index==-2);
    /* A later source edit refuses the old draft, and Cancel still works. */
    struct desk_launch_record before=app.property_link_saved,after=before;
    strcpy(after.arguments,"--external"); assert(!fm_link_update(&fake_vfs,"/Documents/Editor.lnk",&before,&after));
    du_set_text(&ui.dialog.items[15],"--stale");
    ui.dialog.focus=2; press(DU_KEY_ENTER);
    assert(strstr(ui.dialog.text,"Cannot save the shortcut")); press(DU_KEY_ESC); cancel();
    sheet("/Documents/Editor.lnk"); select_page(1);
    ui.dialog.changed(&ui,&(struct du_event){.type=DU_EV_ACTIVATE,.id=480},&app); files_test_wait(&app);
    files_test_wait(&app); assert(!strcmp(app.model.path,"/Documents"));
    assert(app.model.active<app.model.count && !strcmp(app.model.entries[app.model.active].name,"Long name.txt") && app.model.entries[app.model.active].selected);
    /* Identical bytes on replaced media must never bind to the old sheet. */
    app.media_read=source_media;sheet("/Documents/Editor.lnk");select_page(1);
    du_set_text(&ui.dialog.items[15],"--wrong-medium");source_generation++;
    ui.dialog.focus=2;press(DU_KEY_ENTER);assert(strstr(ui.dialog.text,"Cannot save the shortcut"));
    press(DU_KEY_ESC);cancel();app.media_read=NULL;
    /* Runtime opens a second Files window and preserves this sheet's draft. */
    sheet("/Documents/Editor.lnk");select_page(1);du_set_text(&ui.dialog.items[15],"--pending");
    app.target_open=target_open;
    ui.dialog.changed(&ui,&(struct du_event){.type=DU_EV_ACTIVATE,.id=480},&app); files_test_wait(&app);
    assert(ui.dialog.sheet && !strcmp(ui.dialog.items[15].text,"--pending") && !strcmp(opened_target,"/Documents/Long name.txt"));
    cancel();app.target_open=NULL;
    /* The same command from the Files context menu, including another drive. */
    fake_create("/mnt",FM_DIR); fake_create("/mnt/d",FM_DIR); fake_file("/mnt/d/Target.exe",8,1);
    link_fixture("/Documents/Other.ciuki","D:\\Target.exe","");
    files_test_wait(&app); assert(!files_navigate(&app,"/Documents")); files_test_wait(&app);
    assert(fm_select_name(&app.model,"Other.ciuki",0)>=0);
    files_event(&ui,&(struct du_event){.type=DU_EV_ACTIVATE,.id=599},&app);
    while (app.job_active) { files_event(&ui,&(struct du_event){.type=DU_EV_TICK,.id=1},&app); struct timespec pause={0,1000000}; nanosleep(&pause,NULL); }
    files_test_wait(&app); assert(!strcmp(app.model.path,"/mnt/d"));
    assert(app.model.active<app.model.count && !strcmp(app.model.entries[app.model.active].name,"Target.exe"));
    /* A Start-menu game link reveals the real guest command and namespace. */
    fake_create("/Documents/Start Menu",FM_DIR);
    link_fixture("/Documents/Start Menu/Duke Nukem 3D.lnk","/Programs/dosbox","--name=Duke \\DUKE3D\\DUKE3D.BAT");
    sheet("/Documents/Start Menu/Duke Nukem 3D.lnk"); select_page(1);
    assert(app.property_game==5 && strstr(ui.dialog.items[11].text,"C:\\DUKE3D (CiukiDOS C:)"));
    assert(strstr(ui.dialog.items[15].text,"DUKE3D.BAT")); dump(frames,"fx-props-duke");
    app.dos_command_settings=game_settings;
    ui.dialog.changed(&ui,&(struct du_event){.type=DU_EV_ACTIVATE,.id=485},&app);
    assert(!strcmp(game_settings_command,"\\DUKE3D\\DUKE3D.BAT") && !du_dialog_id(&ui));
    /* Account metadata is a real stat result, never guessed from HOME. */
    int node=fake_lookup("/Documents/Long name.txt"); fake_nodes[node].meta.uid=42;
    fake_nodes[node].meta.owner_known=1; fake_nodes[node].meta.mode=0100600;
    sheet("/Documents/Long name.txt"); assert(app.property_have_owner && app.property_owner_page==1);
    select_page(1); assert(strstr(ui.dialog.text,"42") && strstr(ui.dialog.text,"600"));
    dump(frames,"fx-props-permissions"); cancel();
    puts("PASS fx-props file/folder, native link, Start-menu Duke fixture, staged shortcut edits, stale source refusal, owned icon dialog, permissions and Find Target folder/selection on C and D");
}
int deskprops_target_open(struct files_app *,const char *);
void deskprops_reply(struct files_app *,unsigned,int);
void deskprops_other_launch(void);
static struct ciuki_message target_wire[16];
static unsigned target_chunks;
static int target_queue_error;
int du_window_queue(struct du_window *window,struct ciuki_message *message)
{
    (void)window;
    if (target_queue_error) { errno=target_queue_error;return -1; }
    assert(target_chunks<16);message->data[0]=DESK_SHELL_VERSION;
    target_wire[target_chunks++]=*message;return 0;
}
static void find_button(void)
{ ui.dialog.changed(&ui,&(struct du_event){.type=DU_EV_ACTIVATE,.id=480},&app); }
static void deskprops_async_cases(const char *source)
{
    app.target_open=deskprops_target_open;
    sheet(source);unsigned serial=ui.dialog.serial;
    du_set_text(&ui.dialog.items[15],"--draft-survives");
    find_button();files_test_wait(&app);
    unsigned request=app.property_launch_serial;assert(request && ui.dialog.serial==serial);
    deskprops_reply(&app,request+7,-ENOENT);assert(ui.dialog.sheet && ui.dialog.serial==serial);
    /* Later generic launches must not steal ownership of the Find Target reply. */
    deskprops_other_launch();
    deskprops_reply(&app,request,-EACCES);
    assert(ui.dialog_depth==1 && strstr(ui.dialog.text,"Cannot open the target folder"));
    press(DU_KEY_ESC);assert(ui.dialog.serial==serial && !strcmp(ui.dialog.items[15].text,"--draft-survives"));
    find_button();files_test_wait(&app);request=app.property_launch_serial;assert(request);
    deskprops_reply(&app,request,42);assert(ui.dialog.sheet && ui.dialog.serial==serial && !app.property_launch_serial);
    /* Worker completion waits below Change Icon; it must not launch until the child closes. */
    unsigned before=target_chunks;
    find_button();
    ui.dialog.changed(&ui,&(struct du_event){.type=DU_EV_ACTIVATE,.id=481},&app);
    assert(ui.dialog_depth==1 && ui.dialog.id==484);
    files_test_wait(&app);assert(target_chunks==before && app.property_target_state==1);
    press(DU_KEY_ESC);assert(target_chunks>before && app.property_launch_serial);
    request=app.property_launch_serial;
    /* A delayed launch failure also waits below an open child. */
    ui.dialog.changed(&ui,&(struct du_event){.type=DU_EV_ACTIVATE,.id=481},&app);
    deskprops_reply(&app,request,-ENOMEM);assert(ui.dialog.id==484);
    press(DU_KEY_ESC);assert(ui.dialog_depth==1 && strstr(ui.dialog.text,"Cannot open the target folder"));
    press(DU_KEY_ESC);assert(!strcmp(ui.dialog.items[15].text,"--draft-survives"));
    /* Owned alerts consume their close callback rather than posting DU_EV_DIALOG. */
    find_button();files_test_wait(&app);request=app.property_launch_serial;
    du_dialog_alert(&ui,DU_DLG_ICON_ERROR,"Other operation","An owned child");
    deskprops_reply(&app,request,-EIO);assert(ui.dialog_depth==1 && !strcmp(ui.dialog.title,"Other operation"));
    press(DU_KEY_ESC);assert(ui.dialog.sheet && !ui.dialog_depth);
    files_event(&ui,&(struct du_event){.type=DU_EV_TICK,.id=2},&app);
    assert(ui.dialog_depth==1 && strstr(ui.dialog.text,"Cannot open the target folder"));
    press(DU_KEY_ESC);assert(!strcmp(ui.dialog.items[15].text,"--draft-survives"));
    /* Cancelling and replacing the sheet invalidates the late reply. */
    find_button();files_test_wait(&app);request=app.property_launch_serial;cancel();
    sheet(source);serial=ui.dialog.serial;deskprops_reply(&app,request,-ENOENT);
    assert(ui.dialog.sheet && ui.dialog.serial==serial && !ui.dialog_depth);cancel();
    /* Context Find Target stays alive through rejection and through acceptance. */
    for (unsigned fail=0;fail<2;fail++) {
        app.property_find_pending=1;files_properties_path(&app,source);
        while(app.job_active) { files_event(&ui,&(struct du_event){.type=DU_EV_TICK,.id=1},&app); struct timespec pause={0,1000000};nanosleep(&pause,NULL); }
        files_test_wait(&app);request=app.property_launch_serial;assert(request && ui.dialog.sheet);
        deskprops_reply(&app,request,fail ? -EIO : 42);
        if(fail) { assert(ui.dialog_depth==1);press(DU_KEY_ESC);assert(ui.dialog.sheet);cancel(); }
        else assert(!du_dialog_id(&ui));
    }
    /* Real existing long target: button -> worker stat -> native sender chunks.
     * The launcher suite replays these exact messages through desk_receive. */
    char folder[FM_PATH]="/Documents/",target[FM_PATH];
    memset(folder+11,'a',180);folder[191]=0;fake_create(folder,FM_DIR);
    snprintf(target,sizeof(target),"%s/Existing target.txt",folder);fake_file(target,10,1);
    assert(strlen(target)>151);assert(!fake_vfs.unlink(fake_vfs.ctx,source));link_fixture(source,target,"");sheet(source);
    target_chunks=0;find_button();files_test_wait(&app);assert(target_chunks>=2 && app.property_launch_serial);
    const char *path=getenv("CIUKI_DESKPROPS_WIRE");
    if(path) { FILE *f=fopen(path,"wb");assert(f && fwrite(target_wire,sizeof(*target_wire),target_chunks,f)==target_chunks && !fclose(f)); }
    deskprops_reply(&app,app.property_launch_serial,42);assert(ui.dialog.sheet);cancel();
    target_chunks=0;
    app.target_open=target_open;app.user=NULL;
    puts("PASS fx-u13deskprops delayed TASK_RESULT, stacked worker/launch completion, cancellation, temporary owners and real long-target sender");
}
static void deskprops_cases(void)
{
    fake_reset();fake_image_tree();memset(&app,0,sizeof(app));
    fake_file("/Documents/Long name.txt",10,1);fake_create("/Documents/Sub",FM_DIR);fake_create("/Documents/Start Menu",FM_DIR);
    du_init(&ui,pixels,760,520);assert(!files_setup(&app,&ui,&fake_vfs,"/Documents"));
    /* fx-deskprops: desktop and Start use a sheet-only owner; shortcuts initially show Shortcut. */
    fake_create("/Documents/Desktop",FM_DIR);
    const char *sources[]={"/Documents/Desktop/Visible.lnk","/Documents/Start Menu/Visible.lnk"};
    app.target_open=target_open; app.property_standalone=1;
    for (unsigned source=0;source<2;source++) {
        link_fixture(sources[source],"/Documents/Long name.txt","");
        sheet(sources[source]); assert(ui.dialog.items[3].active==1);
        unsigned before=target_calls, serial=ui.dialog.serial;
        du_set_text(&ui.dialog.items[13],"/Documents/Missing target.exe");
        du_set_text(&ui.dialog.items[15],"--unsaved");
        ui.dialog.changed(&ui,&(struct du_event){.type=DU_EV_ACTIVATE,.id=480},&app); files_test_wait(&app);
        assert(target_calls==before && ui.dialog_depth==1 && strstr(ui.dialog.text,"has been changed or moved"));
        press(DU_KEY_ESC); assert(ui.dialog.sheet && ui.dialog.serial==serial && !strcmp(ui.dialog.items[15].text,"--unsaved"));
        du_set_text(&ui.dialog.items[13],"/Documents/Sub");
        target_error=-EACCES;
        ui.dialog.changed(&ui,&(struct du_event){.type=DU_EV_ACTIVATE,.id=480},&app); files_test_wait(&app);
        assert(target_calls==before+1 && ui.dialog_depth==1 && strstr(ui.dialog.text,"Cannot open the target folder"));
        press(DU_KEY_ESC);target_error=0;
        ui.dialog.changed(&ui,&(struct du_event){.type=DU_EV_ACTIVATE,.id=480},&app); files_test_wait(&app);
        assert(target_calls==before+2 && !strcmp(opened_target,"/Documents/Sub") && ui.dialog.sheet);
        /* A pending check must not open anything after its sheet was cancelled. */
        ui.dialog.changed(&ui,&(struct du_event){.type=DU_EV_ACTIVATE,.id=480},&app);
        cancel(); files_test_wait(&app); assert(target_calls==before+2);
        /* Context Find Target has no persistent sheet; the success closes its temporary owner. */
        app.property_find_pending=1;files_properties_path(&app,sources[source]);
        while(app.job_active) { files_event(&ui,&(struct du_event){.type=DU_EV_TICK,.id=1},&app); struct timespec pause={0,1000000};nanosleep(&pause,NULL); }
        files_test_wait(&app);
        assert(!du_dialog_id(&ui) && !strcmp(opened_target,"/Documents/Long name.txt"));
    }
    deskprops_async_cases(sources[0]);
    app.property_standalone=0;app.target_open=NULL;
    puts("PASS fx-deskprops Shortcut tab on desktop/Start, missing target and launch refusal retain drafts, directory target, cancelled check discarded, context Find Target closes temporary sheet");
    files_destroy(&app);du_dialog_close(&ui);fake_assert_clean();
}
static struct dosbox_profile dos_saved;
static unsigned composed_saves;
static int profile_read(const char *path,const char *command,struct dosbox_profile *p)
{
    if (!command && !strstr(path,".pif") && !strstr(path,"GAME.EXE")) return -ENOEXEC;
    dosbox_profile_default(p,command ? command : "C:\\DUKE3D\\DUKE3D.BAT");
    if (dos_saved.magic && !strcmp(p->key,dos_saved.key)) *p=dos_saved;
    return 0;
}
static int profile_write(const struct dosbox_profile *p)
{ assert(dosbox_profile_valid(p)); dos_saved=*p; composed_saves++; return 0; }
static struct du_widget *dos_control(int id)
{
    for (unsigned i=8;i<ui.dialog.count;i++) if (ui.dialog.items[i].id==id) return &ui.dialog.items[i];
    assert(0);return NULL;
}
static int query_private(struct ciuki_dosvm_private_entry *r)
{
    if (!strcmp(r->path,"C:\\")) { r->attributes=16; if (r->cursor==CIUKI_DOSVM_PRIVATE_STAT) strcpy(r->name,"C:"); else if (!r->cursor) { strcpy(r->name,"DUKE3D"); r->cursor=1; } return 0; }
    assert(!strcmp(r->path,"C:\\DUKE3D") || !strcmp(r->path,"C:\\DUKE3D\\DUKE3D.BAT"));
    r->cluster_bytes=2048; r->attributes=strstr(r->path,".BAT") ? 32 : 16;
    r->file_size=123; r->first=42;
    if (r->cursor==CIUKI_DOSVM_PRIVATE_STAT) strcpy(r->name,strstr(r->path,".BAT") ? "DUKE3D.BAT" : "DUKE3D");
    else if (!r->cursor) { strcpy(r->name,"DUKE3D.BAT"); r->cursor=1; r->attributes=32; }
    return 0;
}
static int private_target_stat(const char *path,struct fm_meta *meta)
{
    assert(!pthread_equal(main_thread,pthread_self()));
    if (!fm_dos_path(path)) return fake_vfs.stat_path(fake_vfs.ctx,path,meta);
    /* The fixture includes the custom commands edited below, too. */
    if (!strcmp(path,FM_DOS_ROOT "/WORK/RUN.BAT") || !strcmp(path,FM_DOS_ROOT "/OTHER/NEXT.BAT")) {
        *meta=(struct fm_meta){.type=FM_FILE}; return 0;
    }
    struct fm_dos_vfs dos; fm_dos_init(&dos,query_private);
    return dos.fs.stat_path(dos.fs.ctx,path,meta);
}
static unsigned closes;
static void count_close(struct files_app *a) { (void)a; closes++; }
static void composed_cases(void)
{
    app.dos_profile_read=profile_read; app.dos_profile_write=profile_write; app.target_open=target_open; app.target_stat=private_target_stat;
    const char *link="/Documents/Start Menu/Duke Nukem 3D.lnk";
    sheet(link);assert(ui.dialog.items[3].count==8 && app.property_dos_page==2);
    select_page(2); assert(!strcmp(dos_control(800)->text,"C:\\DUKE3D\\DUKE3D.BAT"));
    du_set_text(dos_control(801),"C:\\DUKE3D");
    du_set_text(dos_control(802),"C:\\PREP.BAT");
    struct du_widget *hot=dos_control(803);assert(hot->hotkey_capture);
    ui.dialog.focus=(int)(hot-ui.dialog.items);
    struct ciuki_input_event chord={.type=CIUKI_INPUT_KEY,.code=DU_KEY_LCTRL,.value=1};du_input(&ui,&chord);
    chord.code=DU_KEY_LALT;du_input(&ui,&chord);press(0x20);
    chord.value=0;du_input(&ui,&chord);chord.code=DU_KEY_LCTRL;du_input(&ui,&chord);
    assert(!strcmp(hot->text,"Ctrl+Alt+D"));
    select_page(4); /* Memory, then back to Program: drafts survive tab changes. */
    select_page(2); assert(!strcmp(dos_control(802)->text,"C:\\PREP.BAT"));
    ui.dialog.changed(&ui,&(struct du_event){.type=DU_EV_ACTIVATE,.id=480},&app); files_test_wait(&app);
    assert(!strcmp(opened_target,FM_DOS_ROOT "/DUKE3D/DUKE3D.BAT") && ui.dialog.sheet);
    apply(); assert(composed_saves==1 && dos_saved.hotkey==('D'|0x600) && !strcmp(dos_saved.directory,"C:\\DUKE3D"));
    du_set_text(dos_control(802),"C:\\CANCEL.BAT");cancel();assert(!strcmp(dos_saved.batch,"C:\\PREP.BAT"));
    link_fixture("/Documents/Custom DOS.lnk","C:\\Programs\\DOSBOX","--name=Fixture \"C:\\WORK\\RUN.BAT -x\"");
    sheet("/Documents/Custom DOS.lnk");assert(!app.property_game && app.property_dos && ui.dialog.items[3].count==8);
    select_page(1);ui.dialog.changed(&ui,&(struct du_event){.type=DU_EV_ACTIVATE,.id=480},&app); files_test_wait(&app);
    assert(!strcmp(opened_target,FM_DOS_ROOT "/WORK/RUN.BAT"));
    du_set_text(&ui.dialog.items[13],"/Documents/Long name.txt");
    ui.dialog.changed(&ui,&(struct du_event){.type=DU_EV_ACTIVATE,.id=480},&app); files_test_wait(&app);
    assert(!strcmp(opened_target,"/Documents/Long name.txt"));
    du_set_text(&ui.dialog.items[13],"/Programs/dosbox");du_set_text(&ui.dialog.items[15],"C:\\OTHER\\NEXT.BAT");
    ui.dialog.changed(&ui,&(struct du_event){.type=DU_EV_ACTIVATE,.id=480},&app); files_test_wait(&app);
    assert(!strcmp(opened_target,FM_DOS_ROOT "/OTHER/NEXT.BAT"));cancel();
    strcpy(opened_target,FM_DOS_ROOT "/DUKE3D/DUKE3D.BAT");
    strcpy(dos_saved.key,"C:\\DUKE3D\\DUKE3D.BAT");
    fake_file("/Documents/Duke.pif",369,1);sheet("/Documents/Duke.pif");assert(ui.dialog.items[3].count==7 && app.property_dos_page==1);
    select_page(1);assert(!strcmp(dos_control(801)->text,"C:\\DUKE3D"));cancel();
    app.dos_update=dos_update;
    sheet(link); select_page((unsigned)app.property_dos_page);
    assert(!dos_control(998)->disabled && !strcmp(dos_control(998)->text,"Update CiukiDOS"));
    ui.dialog.changed(&ui,&(struct du_event){.type=DU_EV_ACTIVATE,.id=998},&app);
    /* fx-areafix-life2: a close during the update waits for it; its result is shown, then Files closes. */
    app.close=count_close; closes=0;
    assert(app.dos_updating && !files_close_request(&app)); files_test_wait(&app);
    assert(!app.dos_updating && dos_updates==1 && dos_update_game==5 && strstr(ui.dialog.text,"up to date") && !closes);
    cancel(); assert(closes==1 && !app.close_after_result); app.close=NULL;
    app.dos_version=dos_version;
    sheet(link); select_page((unsigned)app.property_dos_page);
    assert(!dos_control(997)->disabled);
    ui.dialog.changed(&ui,&(struct du_event){.type=DU_EV_ACTIVATE,.id=997},&app);
    assert(app.dos_updating); files_test_wait(&app);
    assert(!app.dos_updating && app.dos_version_count==16 && !strcmp(ui.dialog.title,"Previous versions"));
    assert(strstr(app.dos_version_labels[0],"aaaa") && strstr(app.dos_version_labels[0],"6145"));
    unsigned versions_id=(unsigned)ui.dialog.id;
    /* Next page is another worker read, not a truncated list. */
    du_dialog_close(&ui);
    files_event(&ui,&(struct du_event){.type=DU_EV_DIALOG,.id=(int)versions_id,.index=1},&app); files_test_wait(&app);
    assert(app.dos_version_count==2 && ui.dialog.items[1].disabled);
    ui.dialog.items[5].value=1; assert(!ui.dialog.accept(&ui,0,&app));
    du_dialog_close(&ui);
    files_event(&ui,&(struct du_event){.type=DU_EV_DIALOG,.id=(int)versions_id,.index=0},&app);
    files_test_wait(&app);
    assert(dos_restores==1 && dos_restored.cursor==18 && dos_restored.bytes==6162 && strstr(ui.dialog.text,"displaced")); cancel();
    /* ...and during a Previous versions listing (nothing to report): closes when it ends. */
    sheet(link); select_page((unsigned)app.property_dos_page); app.close=count_close; closes=0;
    ui.dialog.changed(&ui,&(struct du_event){.type=DU_EV_ACTIVATE,.id=997},&app);
    assert(app.dos_updating && !files_close_request(&app)); files_test_wait(&app);
    assert(closes==1 && !app.dos_updating && !app.close_after_result); app.close=NULL; if (du_dialog_id(&ui)) cancel();
    dos_version_error=-EBUSY;
    sheet(link); select_page((unsigned)app.property_dos_page);
    ui.dialog.changed(&ui,&(struct du_event){.type=DU_EV_ACTIVATE,.id=997},&app); files_test_wait(&app);
    assert(!app.dos_updating && strstr(ui.dialog.text,"Close all DOS windows") && dos_restores==1); cancel();
    dos_version_error=0;
    app.dos_profile_read=NULL; app.dos_profile_write=NULL;
    /* Files uses the private provider to select exactly that directory entry. */
    struct fm_dos_vfs provider; fm_dos_init(&provider,query_private);
    struct fm_meta m; assert(!provider.fs.stat_path(provider.fs.ctx,opened_target,&m) && m.size==123);
    assert(provider.fs.unlink(provider.fs.ctx,opened_target)==-EROFS);
    files_destroy(&app);memset(&app,0,sizeof(app));du_init(&ui,pixels,760,520);
    assert(!files_setup(&app,&ui,&provider.fs,FM_DOS_ROOT "/DUKE3D")); files_test_wait(&app);
    assert(!files_select_target(&app,opened_target)); files_test_wait(&app);
    assert(!strcmp(app.model.path,FM_DOS_ROOT "/DUKE3D") && app.model.active<app.model.count && app.model.entries[app.model.active].selected);
    assert(!strcmp(app.model.entries[app.model.active].name,"DUKE3D.BAT"));
    char display[FM_PATH];assert(!fm_display_path(display,opened_target) && !strcmp(display,"CiukiDOS C:\\DUKE3D\\DUKE3D.BAT"));
    files_destroy(&app);memset(&app,0,sizeof(app));du_init(&ui,pixels,760,520);assert(!files_setup(&app,&ui,&fake_vfs,"/Documents"));files_test_wait(&app);
    char source[260],again[260];
    assert(!fm_builtin_source(&fake_vfs,source,"/Documents","ciuknote","", "Editor"));
    struct desk_launch_record before,after;assert(!fm_link_read(&fake_vfs,source,&before));after=before;strcpy(after.arguments,"--persisted");
    assert(!fm_link_update(&fake_vfs,source,&before,&after));
    assert(!fm_builtin_source(&fake_vfs,again,"/Documents","ciuknote","", "Translated label") && !strcmp(source,again));
    assert(!fm_link_read(&fake_vfs,again,&before) && !strcmp(before.arguments,"--persisted"));
    assert(!fm_builtin_source(&fake_vfs,again,"/Documents","win32","C:\\Games\\TEST.EXE", "Win32"));
    assert(!fm_link_read(&fake_vfs,again,&before) && !strcmp(before.target,"C:\\Games\\TEST.EXE") && !before.arguments[0]);
    assert(fm_builtin_source(&fake_vfs,again,"/Documents","../bad","", "Bad")==-EINVAL);
    puts("PASS fx-props composed General/PIF tabs, staged cross-tab edits, Apply/Cancel, private DOS Find Target selection, synthetic link persistence");
}
static void property_gestures(void)
{
    assert(!files_navigate(&app,"/Documents")); files_test_wait(&app);
    struct du_event details={.type=DU_EV_ACTIVATE,.id=20}; files_event(&ui,&details,&app);
    const char *names[]={"Long name.txt","Sub","Editor.lnk","Program.exe","GAME.EXE","hello.vbs"};
    uint64_t now=UINT64_C(50000000000);
    for (unsigned n=0;n<sizeof(names)/sizeof(*names);n++) {
        int index=fm_select_name(&app.model,names[n],0); assert(index>=0);
        app.model.single_click=n%2;
        du_focus(&ui,107); files_update(&app);
        struct du_widget *list=du_get(&ui,107); du_list_ensure(list,(unsigned)index);
        struct du_rect r=du_list_row(list,(unsigned)index); assert(r.w && r.h);
        expect_worker=1;
        struct ciuki_input_event input={.type=CIUKI_INPUT_KEY,.code=DU_KEY_LALT,.value=1,.monotonic_ns=now}; du_input(&ui,&input);
        input=(struct ciuki_input_event){.type=CIUKI_INPUT_MOTION,.value=r.x+12,.value2=r.y+r.h/2,.monotonic_ns=now}; du_input(&ui,&input);
        for (int click=0;click<2;click++) for (int down=1;down>=0;down--) {
            input=(struct ciuki_input_event){.type=CIUKI_INPUT_BUTTON,.code=1,.value=down,.monotonic_ns=now+=10000000}; du_input(&ui,&input);
        }
        input=(struct ciuki_input_event){.type=CIUKI_INPUT_KEY,.code=DU_KEY_LALT,.value=0}; du_input(&ui,&input);
        finish_job(); assert(!strcmp(app.job.sources[0]+strlen("/Documents/"),names[n]));
        assert(app.property_have_link==(n==2)); cancel();
        input.value=1; du_input(&ui,&input); press(DU_KEY_ENTER); input.value=0; du_input(&ui,&input);
        finish_job(); assert(!strcmp(fm_basename(app.job.sources[0]),names[n])); cancel(); expect_worker=0;
        now+=1000000000;
    }
    /* A file can remain selected in the list while the tree has focus. */
    app.model.single_click=0;
    fm_select_name(&app.model,"Long name.txt",0); files_update(&app); du_focus(&ui,105);
    struct du_widget *tree=du_get(&ui,105); assert(tree);
    unsigned node=0; for (;node<app.tree_count;node++) if (!strcmp(app.tree[node].path,"/Documents/Sub")) break;
    assert(node<app.tree_count); tree->active=node;
    struct ciuki_input_event input={.type=CIUKI_INPUT_KEY,.code=DU_KEY_LALT,.value=1}; du_input(&ui,&input);
    press(DU_KEY_ENTER); input.value=0; du_input(&ui,&input);
    finish_job(); assert(!strcmp(app.job.sources[0],"/Documents/Sub")); cancel();
    /* Favorites and History Explorer Bar own the Properties target too. Closing a
     * sheet rebuilds the bar from the real (empty) History, so each case reinstalls
     * its one-row fixture. */
    const char *targets[]={"/Documents/Sub","/Documents/Editor.lnk"};
    for(unsigned k=0;k<2;k++) {
        free(app.bar_rows);free(app.bar_refs);app.bar_rows=calloc(1,sizeof(*app.bar_rows));app.bar_refs=calloc(1,sizeof(*app.bar_refs));
        assert(app.bar_rows && app.bar_refs);app.bar_count=1;
        struct du_widget *bar=du_get(&ui,120);bar->hidden=0;bar->count=1;bar->active=0;bar->items=app.bar_rows;
        struct fm_visit *visit=&app.navigation.visit[0];strcpy(visit->path,targets[k]);app.navigation.visits=1;
        app.bar_refs[0]=(struct files_barref){.dir=-1,.index=0,.kind=6}; /* BAR_VISIT */
        files_test_wait(&app);du_focus(&ui,120);input.value=1;du_input(&ui,&input);press(DU_KEY_ENTER);input.value=0;du_input(&ui,&input);
        finish_job();assert(!strcmp(app.job.sources[0],targets[k]));cancel();
    }
    puts("PASS fx-w98func raw Alt+double-click and Alt+Enter file/folder/link/PE/DOS/script identity, Cancel and focused tree Properties");
}
/* Runs last: a new fixture node shifts the fake timestamps of later frames. */
static void console_link_case(const char *frames)
{
    files_destroy(&app); memset(&app,0,sizeof(app)); du_init(&ui,pixels,760,520);
    assert(!files_setup(&app,&ui,&fake_vfs,"/Documents")); files_test_wait(&app);
    /* fx-areafix-life2: a shortcut to a console program (the Start menu's TCC)
     * has the PIF-like Program page with Close on exit (slot 32, id 486). TCC
     * keeps its window by default (console_program.h): unchecked; checking it
     * stores "close", returning to the default stores the default again. */
    link_fixture("/Documents/TCC.lnk","/Programs/tcc","");
    sheet("/Documents/TCC.lnk"); assert(app.property_link_console && !strcmp(ui.dialog.items[3].items[1].text[0],"Program"));
    select_page(1); assert(ui.dialog.count>32 && ui.dialog.items[32].id==486 && ui.dialog.items[32].kind==DU_CHECKBOX &&
                           !ui.dialog.items[32].hidden && !ui.dialog.items[32].value && ui.dialog.items[32].help);
    dump(frames,"fx-areafix-life2-program-page");
    ui.dialog.items[32].value=1; ui.dialog.changed(&ui,&(struct du_event){.type=DU_EV_CHANGE,.id=486},&app);
    assert(!ui.dialog.items[2].disabled);
    apply(); assert(app.property_link_saved.console==DESK_LINK_CONSOLE_CLOSE); cancel();
    struct desk_launch_record stored; assert(!fm_link_read(&fake_vfs,"/Documents/TCC.lnk",&stored) && stored.console==DESK_LINK_CONSOLE_CLOSE);
    sheet("/Documents/TCC.lnk"); select_page(1); assert(ui.dialog.items[32].value==1);
    ui.dialog.items[32].value=0; ui.dialog.changed(&ui,&(struct du_event){.type=DU_EV_CHANGE,.id=486},&app);
    apply(); assert(app.property_link_saved.console==DESK_LINK_CONSOLE_DEFAULT); cancel();
    sheet("/Documents/Editor.lnk"); assert(!app.property_link_console && !strcmp(ui.dialog.items[3].items[1].text[0],"Shortcut"));
    select_page(1); assert(ui.dialog.count<=32 || ui.dialog.items[32].id!=486); cancel();
    puts("PASS fx-areafix-life2 Program page: a console program's shortcut has Close on exit, stored in the link; other shortcuts keep the Shortcut page");
}
/* fx-ntfswrite round 4, lead decisions 4 and 5. */
static unsigned entry_named(const char *name)
{
    unsigned i=0; while (i<app.model.count && strcmp(app.model.entries[i].name,name)) i++;
    assert(i<app.model.count); return i;
}
static void tint_readability_cases(void)
{
    /* Every theme and every classic scheme: the tint reads at 4.5:1 on the
     * list's paper (or is the theme's own ink); on a white window it is
     * Windows XP's colour exactly. */
    const struct desk_theme *saved=desk_theme;
    unsigned checked=0, fallbacks=0;
    for (int k=0;k<desk_theme_count();k++) {
        static struct desk_theme t; t=*desk_theme_at(k);
        for (int s=-1;s<CLASSIC_SCHEMES;s++) {
            if (s>=0) { t.window=classic_schemes[s].colour[5]; t.ink=classic_schemes[s].colour[8]; t.accent=classic_schemes[s].colour[13]; }
            desk_theme=&t;
            for (unsigned tint=DU_TINT_COMPRESSED;tint<=DU_TINT_ENCRYPTED;tint++) {
                uint32_t ink=du_tint_ink(tint,t.window);
                assert(du_contrast_x100(ink,t.window)>=450u || ink==t.ink);
                if (t.window==0xffffffu) assert(ink==(tint==DU_TINT_COMPRESSED ? 0x0000ffu : 0x008000u));
                if (ink!=(tint==DU_TINT_COMPRESSED ? 0x0000ffu : 0x008000u)) fallbacks++;
                checked++;
            }
            if (s>=0 && !strcmp(classic_schemes[s].name,"High Contrast Black")) {
                assert(du_tint_ink(DU_TINT_COMPRESSED,0)!=0x0000ffu && du_contrast_x100(du_tint_ink(DU_TINT_COMPRESSED,0),0)>=450u);
                assert(du_tint_ink(DU_TINT_ENCRYPTED,0)!=du_tint_ink(DU_TINT_COMPRESSED,0));
            }
        }
        desk_theme=saved;
    }
    assert(checked>=2u*(CLASSIC_SCHEMES+1u) && fallbacks);
    printf("PASS fx-ntfswrite round 4 tint readable on %u theme/scheme papers (%u fallbacks)\n",checked,fallbacks);
}
static void compress_progress_cases(const char *frames)
{
    /* The "Applying attributes..." window after OK: the object, the bar,
     * Cancel at a step boundary ("Canceling..." until the step in progress
     * ends), no error after Cancel, the file's mark telling its state. */
    int big=fake_file("/Documents/Big.bin",200,1); assert(big>=0);
    compression_steps=0; compressions=0; step_set(0);
    sheet("/Documents/Big.bin"); ui.dialog.items[33].value=1;
    ui.dialog.focus=0; press(DU_KEY_ENTER);                       /* OK: the sheet closes */
    assert(!du_dialog_id(&ui) && app.compress);
    ticks(5); assert(!du_dialog_id(&ui));                           /* not before COMPRESS_SHOW_MS */
    struct timespec wait={.tv_sec=0,.tv_nsec=450000000}; nanosleep(&wait,NULL);
    ticks(2);
    assert(du_dialog_id(&ui)==433 && !strcmp(ui.dialog.title,"Applying attributes...") &&
           strstr(ui.dialog.text,"Applying attributes to:\n") && strstr(ui.dialog.text,"Big.bin") && !ui.dialog.items[0].disabled);
    step_set(2); steps_reach(2); ticks(3);
    assert(du_dialog_id(&ui)==433 && ui.dialog.progress==500 && ui.dialog.progress_total==1000);
    dump(frames,"fx-ntfswrite-r4-progress");
    ui.dialog.focus=0; press(DU_KEY_ENTER);                       /* Cancel */
    assert(du_dialog_id(&ui)==433 && strstr(ui.dialog.text,"Canceling...") && ui.dialog.items[0].disabled);
    step_set(-1); compress_wait();
    assert(!du_dialog_id(&ui) && compression_steps==3 && !compressions);     /* stopped after the step in progress */
    assert(fake_nodes[big].meta.attributes & CIUKI_ATTR_COMPRESSED);         /* marked at the first step */
    /* Apply: the window opens over the sheet and gives it back at the end. */
    compression_steps=0; step_set(0);
    sheet("/Documents/Big.bin"); assert(ui.dialog.items[33].value==1); ui.dialog.items[33].value=0; apply();
    nanosleep(&wait,NULL); ticks(2);
    assert(du_dialog_id(&ui)==433 && du_dialog_depth(&ui)==1 && du_dialog_level(&ui,0)->id==203);
    step_set(-1); compress_wait();
    assert(du_dialog_id(&ui)==203 && compressions==1 && compression_steps==BIG_STEPS &&
           !(fake_nodes[big].meta.attributes & CIUKI_ATTR_COMPRESSED));
    cancel();
    /* Merge with fx-nestdlg: a folder's OK asks Confirm Attribute Changes
     * first; the window follows the answer (here: subfolders and files). */
    assert(fake_create("/Documents/Packed",FM_DIR)>=0); int inner=fake_file("/Documents/Packed/Big inner.bin",200,1); assert(inner>=0);
    compression_steps=0; compressions=0; step_set(0);
    sheet("/Documents/Packed"); ui.dialog.items[33].value=1; ui.dialog.focus=0; press(DU_KEY_ENTER);   /* the sheet's OK */
    assert(du_dialog_id(&ui)==429 && du_dialog_depth(&ui)==1 && !app.compress);                     /* nothing before the answer */
    press(DU_KEY_ENTER);                                                                            /* OK: subfolders and files */
    assert(!du_dialog_id(&ui) && app.compress);
    nanosleep(&wait,NULL); ticks(2);
    assert(du_dialog_id(&ui)==433 && !du_dialog_depth(&ui) && strstr(ui.dialog.text,"Big inner.bin"));
    step_set(-1); compress_wait();
    assert(!du_dialog_id(&ui) && compressions==2 && (fake_nodes[inner].meta.attributes & CIUKI_ATTR_COMPRESSED));
    assert(!fake_vfs.unlink(fake_vfs.ctx,"/Documents/Packed/Big inner.bin") && !fake_vfs.rmdir(fake_vfs.ctx,"/Documents/Packed"));
    files_test_wait(&app);
    puts("PASS fx-ntfswrite round 4 Applying attributes window: object, bar, Cancel at a step boundary, over the sheet after Apply, after Confirm Attribute Changes");
    /* Compressed objects in blue (Folder Options' "Show encrypted or
     * compressed NTFS files in color", on by default), encrypted in green. */
    int cf=fake_lookup("/Documents/Compress me.txt"); assert(cf>=0 && (fake_nodes[cf].meta.attributes & CIUKI_ATTR_COMPRESSED));
    int colored=fake_create("/Documents/Colour folder",FM_DIR); assert(colored>=0);
    fake_nodes[colored].meta.attributes|=CIUKI_ATTR_COMPRESSED;
    int secret=fake_file("/Documents/Secret.txt",30,2); assert(secret>=0); fake_nodes[secret].meta.attributes|=CIUKI_ATTR_ENCRYPTED;
    files_test_wait(&app); assert(!files_navigate(&app,"/Documents")); files_test_wait(&app);
    struct du_widget *list=du_get(&ui,107); assert(list->tints && list->count==app.model.count);
    assert(list->tints[entry_named("Compress me.txt")]==DU_TINT_COMPRESSED && list->tints[entry_named("Secret.txt")]==DU_TINT_ENCRYPTED);
    assert(list->tints[entry_named("Big.bin")]==DU_TINT_NONE);
    unsigned colored_tree=UINT32_MAX;
    for (unsigned i=0;i<app.tree_count;i++) if (!strcmp(app.tree[i].path,"/Documents/Colour folder")) { colored_tree=i; break; }
    assert(colored_tree!=UINT32_MAX && app.tree_tints && app.tree_tints[colored_tree]==DU_TINT_COMPRESSED);
    list->view=DU_DETAILS; dump(frames,"fx-ntfswrite-r4-tints");
    /* The label pixels: Windows XP's blue on the default theme's white list. */
    du_render(&ui); unsigned blue=0, green=0;
    for (unsigned p=0;p<760u*520u;p++) { blue+=(pixels[p]&0xffffffu)==0x0000ffu; green+=(pixels[p]&0xffffffu)==0x008000u; }
    assert(blue>20 && green>20);
    struct du_rect tree_label=du_list_label(du_get(&ui,105),colored_tree);
    unsigned tree_blue=0;
    for (int y=tree_label.y;y<tree_label.y+tree_label.h && y<520;y++)
        for (int x=tree_label.x;x<tree_label.x+tree_label.w && x<180;x++)
            if (x>=0 && y>=0) tree_blue+=(pixels[(unsigned)y*760u+(unsigned)x]&0xffffffu)==0x0000ffu;
    assert(tree_blue>0);
    struct du_event options={.type=DU_EV_ACTIVATE,.id=310}; files_event(&ui,&options,&app);
    assert(du_dialog_id(&ui)==204 && ui.dialog.items[28].id==828 && ui.dialog.items[28].kind==DU_CHECKBOX && ui.dialog.items[28].value==1 &&
           strstr(ui.dialog.items[28].text,"Show encrypted or compressed"));
    ui.dialog.items[28].value=0; ui.dialog.focus=0; press(DU_KEY_ENTER); files_test_wait(&app);
    assert(!du_dialog_id(&ui) && (app.navigation.hidden & FM_PLAIN_NTFS));
    list=du_get(&ui,107);
    for (unsigned i=0;i<list->count;i++) assert(list->tints[i]==DU_TINT_NONE);
    for (unsigned i=0;i<app.tree_count;i++) assert(app.tree_tints[i]==DU_TINT_NONE);
    files_event(&ui,&options,&app); assert(du_dialog_id(&ui)==204 && !ui.dialog.items[28].value);
    ui.dialog.items[28].value=1; ui.dialog.focus=0; press(DU_KEY_ENTER); files_test_wait(&app);
    assert(!(app.navigation.hidden & FM_PLAIN_NTFS) && du_get(&ui,107)->tints[entry_named("Compress me.txt")]==DU_TINT_COMPRESSED);
    assert(!fake_vfs.rmdir(fake_vfs.ctx,"/Documents/Colour folder"));
    assert(!fake_vfs.unlink(fake_vfs.ctx,"/Documents/Secret.txt") && !fake_vfs.unlink(fake_vfs.ctx,"/Documents/Big.bin"));
    files_test_wait(&app);
    puts("PASS fx-ntfswrite round 4 compressed blue and encrypted green in the listing, Folder Options switch on by default");
    tint_readability_cases();
}
/* fx-ntfsreparse: call 98 CIUKI_FILE_INFO_LINK as the kernel answers it
 * (tests/host/win32/kernel32_ntfs.c reparse_phase runs the real one). */
static unsigned link_calls;
static int file_link(const char *path,struct ciuki_file_link *out)
{
    assert(!pthread_equal(main_thread,pthread_self())); link_calls++;
    *out=(struct ciuki_file_link){.version=CIUKI_FILE_INFO_VERSION,.size=sizeof(*out),.operation=CIUKI_FILE_INFO_LINK};
    if (strstr(path,"Games link")) {
        out->tag=0xA0000003u; out->kind=CIUKI_LINK_JUNCTION; out->flags=CIUKI_LINK_REACHABLE;
        strcpy(out->target,"E:\\Games"); strcpy(out->path,"/mnt/e/Games"); return 0;
    }
    if (strstr(path,"Deduplicated")) { out->tag=0x80000013u; out->kind=CIUKI_LINK_OTHER; return 0; }
    return -EINVAL;
}
int main(int argc,char **argv)
{
    assert(argc==2); main_thread=pthread_self(); fake_reset(); fake_image_tree();
    /* fx-rtfm round 3 (item 4): Files' session records (files.view, files.navigation and their temporary files, written
     * by the worker on a timer) take slots apart from the fixtures, so a frame's Modified column does not depend on
     * the host's speed (fake_vfs.h fake_session_prefix; the frames differed under CPU load, in the full suite only). */
    snprintf(fake_session_prefix,sizeof(fake_session_prefix),"%s","/system/settings");
    int n=fake_file("/Documents/Long name.txt",10,1); assert(n>=0);
    fake_nodes[n].meta.allocated=4096; fake_nodes[n].meta.allocated_known=1;
    fake_nodes[n].meta.attributes=CIUKI_ATTR_ARCHIVE;
    int second=fake_file("/Documents/Plain.txt",20,1); assert(second>=0);
    fake_file("/Documents/Program.exe",12,1);
    fake_create("/Documents/Sub",FM_DIR); int hidden=fake_file("/Documents/Sub/Hidden.txt",11,1); assert(hidden>=0);
    fake_nodes[hidden].meta.attributes=CIUKI_ATTR_HIDDEN;
    fake_nodes[hidden].meta.allocated=4096; fake_nodes[hidden].meta.allocated_known=1;
    du_init(&ui,pixels,760,520); assert(!files_setup(&app,&ui,&fake_vfs,"/Documents"));
    app.file_info=info; app.set_attributes=attributes; app.media_space=space; app.media_filesystem=filesystem; app.media_label=get_label; app.set_label=set_label; app.version_info=version_info;
    app.dos_usage=dos_usage; app.set_dos_usage=set_dos_usage; app.dos_settings=dos_settings;
    files_test_wait(&app);app.show_folder_options=1;assert(ui.service);ui.service(&ui,ui.user);
    assert(!app.show_folder_options && ui.dialog.sheet && app.property_options);cancel();
    sheet("/Documents/Long name.txt");
    assert(strstr(app.property_text,"LONGNA~1.TXT") && strstr(app.property_text,"4.00 KB") && strstr(app.property_text,"Created:"));
    assert(ui.dialog.items[6].value==1 && !ui.dialog.items[4].disabled);
    assert(!app.property_general[6][0]);   /* fx-w98audit: no Contains: row for a file */
    dump(argv[1],"g6-file");
    ui.dialog.items[4].value=1; cancel(); assert(!sets);
    sheet("/Documents/Long name.txt"); ui.dialog.items[4].value=1; apply();
    assert(sets==1 && fake_nodes[n].meta.attributes==(CIUKI_ATTR_ARCHIVE|CIUKI_ATTR_READONLY));
    ui.dialog.focus=0; press(DU_KEY_ENTER); assert(!du_dialog_id(&ui) && sets==1);
    sheet("/Documents/Long name.txt"); refuse=1; ui.dialog.items[5].value=1; apply();
    assert(sets==2 && alert("Cannot apply changes:")); cancel();
    sheet("/Documents/Long name.txt"); assert(ui.dialog.items[4].disabled); cancel(); refuse=0;
    /* Mixed attributes change only the edited bit, preserving Archive. */
    files_test_wait(&app); assert(!files_navigate(&app,"/Documents"));
    fm_select_none(&app.model); assert(fm_select_name(&app.model,"Long name.txt",0)>=0); assert(fm_select_name(&app.model,"Plain.txt",1)>=0);
    struct du_event prop={.type=DU_EV_ACTIVATE,.id=8}; files_event(&ui,&prop,&app); finish_job();
    assert(ui.dialog.items[4].value==2 && ui.dialog.items[6].value==2);
    ui.dialog.items[4].value=1; apply();
    assert(fake_nodes[n].meta.attributes==(CIUKI_ATTR_READONLY|CIUKI_ATTR_ARCHIVE));
    assert(fake_nodes[second].meta.attributes==CIUKI_ATTR_READONLY); cancel();
    sheet("/Documents/Program.exe"); assert(ui.dialog.items[3].count==2);
    ui.dialog.items[3].active=1; ui.dialog.changed(&ui,&(struct du_event){.type=DU_EV_SELECT},&app);
    assert(strstr(ui.dialog.text,"1.2.3.4") && ui.dialog.items[4].hidden); dump(argv[1],"g6-version"); cancel();
    /* fm2 folder/drive Sharing pages through the nw2 Sharing route (fx-bc-fm2/nw2 merge). */
    app.sharing=sharing;
    sheet("/Documents/Sub"); assert(app.job.files==1 && app.job.bytes==11 && app.job.allocated==4096);
    assert(strstr(app.property_general[6],"1 Files, 0 Folders"));   /* fx-w98audit: a folder keeps Contains: */ dump(argv[1],"g6-folder"); cancel();
    sheet("/"); assert(app.property_drive==2 && app.property_have_space && ui.dialog.items[3].count==3);
    assert(!strcmp(app.property_rows[0],"102400 bytes\t100 KB") && !strcmp(app.property_rows[1],"307200 bytes\t300 KB") && !strcmp(app.property_rows[2],"409600 bytes\t400 KB") && !ui.dialog.text[0]);   /* fx-winunits2: StrFormatByteSize, C locale (no separator) */ dump(argv[1],"g6-drive");
    du_set_text(&ui.dialog.items[4],"DATA"); apply(); assert(label_sets==1 && !strcmp(label,"DATA"));
    struct ciuki_input_event ctrl={.type=CIUKI_INPUT_KEY,.code=DU_KEY_LCTRL,.value=1};
    du_input(&ui,&ctrl); press(DU_KEY_TAB); ctrl.value=0; du_input(&ui,&ctrl);
    same_as_full("drive sheet, Ctrl+Tab to Tools");
    ctrl.value=1; du_input(&ui,&ctrl); press(DU_KEY_TAB); ctrl.value=0; du_input(&ui,&ctrl);
    same_as_full("drive sheet, Ctrl+Tab to Sharing");
    assert(ui.dialog.items[3].active==2 && strstr(ui.dialog.text,"File and Printer Sharing") && !ui.dialog.items[14].hidden);
    ctrl.value=1; du_input(&ui,&ctrl); press(DU_KEY_TAB); ctrl.value=0; du_input(&ui,&ctrl);
    same_as_full("drive sheet, Ctrl+Tab back to General");
    ctrl.value=1; du_input(&ui,&ctrl); press(DU_KEY_TAB); ctrl.value=0; du_input(&ui,&ctrl);
    /* G14: Check Now (slot 7, id 410: slot 5 is G8's Disk Cleanup) is on the Tools page only. */
    assert(ui.dialog.items[3].active==1 && strstr(ui.dialog.text,"Check Now checks this drive") && ui.dialog.items[4].hidden &&
           !ui.dialog.items[7].hidden && ui.dialog.items[7].id==410 && !strcmp(ui.dialog.items[7].text,"Check &Now...")); dump(argv[1],"g6-tools"); cancel();
    /* fx-ntfsbeta round 2: an NTFS drive's label (up to 32 characters) is shown
     * and set whole; the sheet cut it to FAT's 11. */
    label_ntfs=1; strcpy(label,"Giochi di Ciuki 2004 NTFS"); sheet("/");
    assert(!strcmp(app.property_label,"Giochi di Ciuki 2004 NTFS") && !strcmp(ui.dialog.items[4].text,"Giochi di Ciuki 2004 NTFS"));
    du_set_text(&ui.dialog.items[4],"Ciuki giochi \xc3\xa8 musica 1998"); apply();
    assert(label_sets==2 && !strcmp(label,"Ciuki giochi \xc3\xa8 musica 1998") && !strcmp(app.property_label,label)); cancel();
    label_ntfs=0; strcpy(label,"DATA");
    /* The scan started before this point (reading set) reads the volume's space on the worker; it is
     * merged before the volume starts counting, or under load it read the counting state and the status
     * bar of g6-counting said "calculating... free" instead of the free space shown before. */
    files_test_wait(&app);
    counting=1; sheet("/"); assert(strstr(app.property_rows[0],"calculating...") && strstr(app.property_rows[1],"calculating...")); dump(argv[1],"g6-counting"); cancel();
    counting=0;volume_total=76544;volume_free=0;sheet("/");
    assert(strstr(app.property_rows[2],"313524224 bytes\t299 MB") && strstr(app.property_rows[1],"0 bytes\t0 bytes"));
    du_render(&ui);
    unsigned top_blue=0,top_purple=0,front=0;
    for (unsigned i=0;i<760*520;i++) {
        uint32_t c=pixels[i]&0xffffffu;
        top_blue+=c==0x2059c5;top_purple+=c==0xc52daf;front+=c==0x102c62;
    }
    assert(top_blue>5000 && top_purple<=100 && front>1000);cancel();
    volume_free=volume_total;sheet("/");du_render(&ui);cancel();
    volume_total=0;volume_free=0;sheet("/");assert(!strcmp(app.property_rows[2],"0 bytes\t0 bytes"));du_render(&ui);cancel();
    volume_total=100;volume_free=75;
    /* View options filter only browser listings; Properties includes hidden children. */
    assert(!files_navigate(&app,"/Documents/Sub") && app.model.count==0);
    app.model.show_hidden=1; assert(!files_navigate(&app,"/Documents/Sub") && app.model.count==1);
    app.model.hide_system=1; fake_nodes[hidden].meta.attributes|=CIUKI_ATTR_SYSTEM;
    assert(!files_navigate(&app,"/Documents/Sub") && app.model.count==0);
    sheet("/Documents/Sub"); assert(app.job.files==1 && app.job.bytes==11); cancel();
    counting=0; assert(!files_navigate(&app,"/Documents"));
    struct du_event options={.type=DU_EV_ACTIVATE,.id=310}; files_event(&ui,&options,&app);
    assert(ui.dialog.sheet); ui.dialog.items[4].value=1; ui.dialog.items[6].value=1; apply(); cancel();
    files_test_wait(&app); assert(app.model.show_hidden && app.model.hide_extensions);
    unsigned long_index=0; for (;long_index<app.model.count;long_index++) if (!strcmp(app.model.entries[long_index].name,"Long name.txt")) break;
    assert(long_index<app.model.count && !strcmp(app.rows[long_index].text[0],"Long name"));
    struct du_event column={.type=DU_EV_ACTIVATE,.id=311}; files_event(&ui,&column,&app);
    assert(du_get(&ui,107)->column_count==5 && !strcmp(app.rows[long_index].text[4],"RA"));
    assert(strstr(du_get(&ui,108)->text,"300 KB free"));
    dump(argv[1],"g6-attributes");
    /* fx-dosfull: a DOS program's sheet has General and Screen (Windows 98
     * Screen tab, Usage); the Usage group shows only on Screen, the default
     * graphics full screen first, and Apply stores only a changed usage. */
    fake_file("/Documents/GAME.EXE",12,1);   /* added last: the earlier frames keep their listing */
    sheet("/Documents/GAME.EXE"); assert(app.property_have_dos && app.property_dos_usage==3 && !app.property_have_version);
    assert(ui.dialog.items[3].count==2 && !strcmp(ui.dialog.items[3].items[1].text[0],"Screen"));
    assert(!ui.dialog.items[4].hidden && ui.dialog.items[8].hidden && ui.dialog.items[9].hidden && ui.dialog.items[12].hidden);
    ui.dialog.items[3].active=1; ui.dialog.changed(&ui,&(struct du_event){.type=DU_EV_SELECT},&app);
    assert(ui.dialog.items[4].hidden && !ui.dialog.items[8].hidden && ui.dialog.items[8].kind==DU_GROUP);
    assert(ui.dialog.items[9].kind==DU_RADIO && ui.dialog.items[9].value==1 && !ui.dialog.items[10].value && !ui.dialog.items[12].value);
    assert(!strcmp(ui.dialog.items[12].text,"&Window") && strstr(ui.dialog.text,"Alt+Enter"));
    /* fx-pif: the Program, Memory and Misc pages open in the DOS Box sheet. */
    assert(ui.dialog.items[13].kind==DU_BUTTON && !ui.dialog.items[13].hidden && !ui.dialog.items[13].disabled &&
           strstr(ui.dialog.items[13].text,"Program, Memory and Misc"));
    same_as_full("DOS program sheet, Screen page");
    dump(argv[1],"g6-dos-screen");
    apply(); assert(!dos_sets);
    ui.dialog.items[9].value=0; ui.dialog.items[12].value=1; apply();
    assert(dos_sets==1 && dos_value==0 && !strcmp(dos_path,"/Documents/GAME.EXE") && app.property_dos_usage==0);
    apply(); assert(dos_sets==1); cancel();
    sheet("/Documents/GAME.EXE"); assert(app.property_dos_usage==0);
    ui.dialog.items[3].active=1; ui.dialog.changed(&ui,&(struct du_event){.type=DU_EV_SELECT},&app);
    assert(ui.dialog.items[12].value==1 && !ui.dialog.items[9].value);
    refuse=1; ui.dialog.items[12].value=0; ui.dialog.items[10].value=1; apply();
    assert(dos_sets==2 && dos_value==0 && app.property_dos_usage==0 && alert("Cannot apply changes:")); cancel(); refuse=0;
    /* fx-pif: General hides the button; on Screen it opens the sheet and closes this one. */
    sheet("/Documents/GAME.EXE"); assert(ui.dialog.items[13].hidden);
    ui.dialog.items[3].active=1; ui.dialog.changed(&ui,&(struct du_event){.type=DU_EV_SELECT},&app); assert(!ui.dialog.items[13].hidden);
    ui.dialog.changed(&ui,&(struct du_event){.type=DU_EV_ACTIVATE,.id=ui.dialog.items[13].id},&app);
    assert(dos_settings_calls==1 && !strcmp(dos_settings_path,"/Documents/GAME.EXE") && !ui.dialog.sheet && dos_sets==2);
    struct fm_model *fresh=calloc(1,sizeof(*fresh)); assert(fresh); fm_init(fresh,&fake_vfs);
    int columns=0; assert(!fm_view_load(fresh,&columns) && fresh->show_hidden && fresh->hide_system && fresh->hide_extensions && columns);
    struct du_event failure_options={.type=DU_EV_ACTIVATE,.id=310}; files_event(&ui,&failure_options,&app);
    strcpy(fake_readonly,"/system/settings"); ui.dialog.items[4].value=0; apply();
    assert(app.model.show_hidden && alert("Cannot save Folder Options"));
    fake_readonly[0]=0; cancel();
    /* A second already-open window reloads global options on its idle poll. */
    struct files_app *other=calloc(1,sizeof(*other)); struct du_ui *other_ui=calloc(1,sizeof(*other_ui));
    uint32_t *other_pixels=calloc(760*520,4); assert(other && other_ui && other_pixels);
    du_init(other_ui,other_pixels,760,520); assert(!files_setup(other,other_ui,&fake_vfs,"/Documents")); files_test_wait(other);
    assert(other->model.show_hidden && other->model.hide_extensions);
    struct du_event reopen={.type=DU_EV_ACTIVATE,.id=310}; files_event(&ui,&reopen,&app);
    /* fx-explorer's Folder Options: General first, with fx-gaps-b's browse choice. */
    assert(ui.dialog.items[3].count==3 && ui.dialog.items[3].active==0 && !ui.dialog.items[25].hidden && ui.dialog.items[4].hidden);
    ui.dialog.changed(&ui,&(struct du_event){.type=DU_EV_CHANGE,.id=812},&app);
    assert(!ui.dialog.items[15].value && ui.dialog.items[26].value);   /* Classic: double click, own windows */
    ui.dialog.changed(&ui,&(struct du_event){.type=DU_EV_CHANGE,.id=813},&app);
    assert(ui.dialog.items[15].value && !ui.dialog.items[26].value);   /* Web: single click, same window */
    ui.dialog.items[4].value=0; ui.dialog.items[15].value=1; ui.dialog.items[16].value=0;
    ui.dialog.items[25].value=0; ui.dialog.items[26].value=1;
    ui.dialog.changed(&ui,&(struct du_event){.type=DU_EV_CHANGE,.id=826},&app); assert(ui.dialog.items[14].value);   /* Custom */
    apply(); cancel(); files_test_wait(&app);
    assert((app.navigation.options&FM_SINGLE_CLICK) && app.model.single_click && app.model.separate_windows && (widget_list_options()&DU_LIST_SINGLE_CLICK));
    files_event(other_ui,&(struct du_event){.type=DU_EV_TICK,.id=2},other); files_test_wait(other);
    assert(!other->model.show_hidden && other->model.hide_extensions && other->model.single_click && other->model.separate_windows);
    assert(other->navigation.options&FM_SINGLE_CLICK);
    files_destroy(other); free(other); free(other_ui); free(other_pixels);
    files_event(&ui,&reopen,&app); ui.dialog.items[15].value=0; ui.dialog.items[16].value=1;
    ui.dialog.items[25].value=1; ui.dialog.items[26].value=0; apply(); cancel(); files_test_wait(&app);
    assert(!(app.navigation.options&FM_SINGLE_CLICK) && !app.model.single_click && !app.model.separate_windows);
    int settings=fake_lookup("/system/settings/files.view"); assert(settings>=0);
    fake_nodes[settings].data[0]='X'; fresh->show_hidden=0; assert(fm_view_load(fresh,&columns)==-EINVAL && !fresh->show_hidden);
    fm_destroy(fresh); free(fresh);
    /* fx-bc nw2: native folder Properties has a keyboard-accessible Sharing
     * page which opens the same editor as Network > Sharing. */
    app.sharing=sharing;sheet("/Documents/Sub");assert(app.property_have_sharing);
    assert(ui.dialog.items[3].count==2 && !strcmp(ui.dialog.items[3].items[1].text[0],"Sharing"));
    assert(ui.dialog.items[14].hidden);ui.dialog.items[3].active=1;ui.dialog.changed(&ui,&(struct du_event){.type=DU_EV_SELECT},&app);
    assert(!ui.dialog.items[14].hidden && ui.dialog.items[4].hidden);same_as_full("Sharing page");dump(argv[1],"g6-sharing");
    ui.dialog.changed(&ui,&(struct du_event){.type=DU_EV_ACTIVATE,.id=ui.dialog.items[14].id},&app);assert(sharing_calls==1);cancel();
    /* fx-bc-net7 (AX-14): a script's Properties has a Script page; OK/Apply
     * writes script.wsh beside it ([ScriptFile] Path=, [Options]) only when a
     * value changed, refuses seconds outside 1..32767 and keeps foreign lines. */
    fake_file("/Documents/hello.vbs",14,1);
    sheet("/Documents/hello.vbs"); assert(app.property_have_script && app.property_script_logo==1 && !app.property_script_timeout);
    assert(ui.dialog.items[3].count==2 && !strcmp(ui.dialog.items[3].items[1].text[0],"Script"));
    assert(!ui.dialog.items[4].hidden && ui.dialog.items[8].hidden && ui.dialog.items[12].hidden);
    ui.dialog.items[3].active=1; ui.dialog.changed(&ui,&(struct du_event){.type=DU_EV_SELECT},&app);
    assert(ui.dialog.items[4].hidden && !ui.dialog.items[8].hidden && ui.dialog.items[8].kind==DU_CHECKBOX && !ui.dialog.items[8].value);
    assert(ui.dialog.items[10].kind==DU_EDIT && ui.dialog.items[10].disabled && !strcmp(ui.dialog.items[10].text,"10"));
    assert(ui.dialog.items[11].value==1 && strstr(ui.dialog.items[11].text,"command console") && !ui.dialog.items[12].hidden);
    same_as_full("Script page"); dump(argv[1],"g6-script");
    apply(); assert(fake_lookup("/Documents/hello.wsh")<0);
    ui.dialog.items[8].value=1; ui.dialog.changed(&ui,&(struct du_event){.type=DU_EV_CHANGE,.id=440},&app);
    assert(!ui.dialog.items[10].disabled && !ui.dialog.items[2].disabled);
    du_set_text(&ui.dialog.items[10],"0"); apply(); assert(alert("Enter a number of seconds from 1 to 32767."));
    assert(fake_lookup("/Documents/hello.wsh")<0);
    du_set_text(&ui.dialog.items[10],"45"); ui.dialog.items[11].value=0; apply();
    int wsh=fake_lookup("/Documents/hello.wsh"); assert(wsh>=0);
    static const char expected[]="[ScriptFile]\r\nPath=C:\\Documents\\hello.vbs\r\n[Options]\r\nTimeout=45\r\nDisplayLogo=0\r\nBatchMode=0\r\n";
    assert(fake_nodes[wsh].meta.size==sizeof(expected)-1 && !memcmp(fake_nodes[wsh].data,expected,sizeof(expected)-1));
    cancel();
    /* A foreign section and BatchMode survive; Reset to Default restores no limit and the logo. */
    static const char edited[]="[ScriptFile]\r\nPath=C:\\Documents\\hello.vbs\r\n[Options]\r\nTimeout=45\r\nDisplayLogo=0\r\nBatchMode=1\r\n[Custom]\r\nx=1\r\n";
    memcpy(fake_nodes[wsh].data,edited,sizeof(edited)-1); fake_nodes[wsh].meta.size=sizeof(edited)-1;
    sheet("/Documents/hello.vbs"); assert(app.property_script_timeout==45 && !app.property_script_logo);
    ui.dialog.items[3].active=1; ui.dialog.changed(&ui,&(struct du_event){.type=DU_EV_SELECT},&app);
    assert(ui.dialog.items[8].value==1 && !strcmp(ui.dialog.items[10].text,"45") && !ui.dialog.items[11].value);
    ui.dialog.changed(&ui,&(struct du_event){.type=DU_EV_ACTIVATE,.id=444},&app);
    assert(!ui.dialog.items[8].value && ui.dialog.items[11].value==1 && ui.dialog.items[10].disabled); apply();
    wsh=fake_lookup("/Documents/hello.wsh"); assert(wsh>=0);
    static const char reset[]="[ScriptFile]\r\nPath=C:\\Documents\\hello.vbs\r\n[Options]\r\nTimeout=0\r\nDisplayLogo=1\r\nBatchMode=1\r\n[Custom]\r\nx=1\r\n";
    assert(fake_nodes[wsh].meta.size==sizeof(reset)-1 && !memcmp(fake_nodes[wsh].data,reset,sizeof(reset)-1));
    strcpy(fake_readonly,"/Documents"); ui.dialog.items[8].value=1; du_set_text(&ui.dialog.items[10],"5"); apply();
    assert(alert("Cannot apply changes:") && app.property_script_timeout==0); fake_readonly[0]=0; cancel();
    fx_props_cases(argv[1]);
    composed_cases();
    property_gestures();
    console_link_case(argv[1]);   /* fx-areafix-life2 */
    /* fx-ntfswrite round 3: Compress, only where the volume compresses (last:
     * the pinned frames above keep their folder view; own fixture files). */
    du_dialog_close_all(&ui);
    int (*saved_info)(const char *,struct ciuki_file_info *)=app.file_info; app.file_info=info;   /* the later cases set up a bare app */
    if (fake_lookup("/Documents")<0) assert(fake_create("/Documents",FM_DIR)>=0);
    int cf=fake_file("/Documents/Compress me.txt",10,1); assert(cf>=0);
    assert(fake_create("/Documents/CSub",FM_DIR)>=0); int child=fake_file("/Documents/CSub/Child.txt",11,1); assert(child>=0);
    sheet("/Documents/Compress me.txt"); assert(app.property_have_info && (ui.dialog.count<=33 || ui.dialog.items[33].id!=428)); cancel();
    app.compression_step=compression; compressible=1;
    sheet("/Documents/Compress me.txt");
    assert(ui.dialog.count>33 && ui.dialog.items[33].kind==DU_CHECKBOX && ui.dialog.items[33].id==428 && !ui.dialog.items[33].value);
    assert(ui.dialog.count<=34 || ui.dialog.items[34].id!=429);   /* no folder: no subfolder choice */
    ui.dialog.items[33].value=1; apply(); compress_wait(); cancel();
    assert(compressions==1 && (fake_nodes[cf].meta.attributes&CIUKI_ATTR_COMPRESSED));
    sheet("/Documents/Compress me.txt"); assert(ui.dialog.items[33].value==1); cancel();
    /* fx-nestdlg: a folder's choice is Confirm Attribute Changes, a dialog
     * owned by the sheet (no second check box); Cancel returns to the sheet
     * with nothing applied, OK applies the sheet with the choice. */
    sheet("/Documents/CSub"); assert(ui.dialog.count<=34 || ui.dialog.items[34].id!=429);
    unsigned sheet_serial=ui.dialog.serial;
    ui.dialog.items[33].value=1; apply();
    assert(du_dialog_id(&ui)==429 && du_dialog_depth(&ui)==1 && du_dialog_level(&ui,0)->serial==sheet_serial);
    assert(!strcmp(ui.dialog.title,"Confirm Attribute Changes") && strstr(ui.dialog.text,"\n        compress\n"));
    assert(ui.dialog.items[4].kind==DU_RADIO && !ui.dialog.items[4].value && ui.dialog.items[5].kind==DU_RADIO && ui.dialog.items[5].value==1 && ui.dialog.focus==5);
    press(DU_KEY_ESC);
    assert(du_dialog_id(&ui)==203 && !du_dialog_depth(&ui) && ui.dialog.serial==sheet_serial && !app.compress && compressions==1);
    assert(ui.dialog.items[33].value==1 && !ui.dialog.items[2].disabled && ui.dialog.focus==2);   /* the sheet as it was, focus on Apply */
    press(DU_KEY_ENTER); assert(du_dialog_id(&ui)==429 && du_dialog_depth(&ui)==1);
    press(DU_KEY_ENTER);   /* OK: this folder, subfolders and files */
    assert(du_dialog_id(&ui)==203 && !du_dialog_depth(&ui) && ui.dialog.items[2].disabled);   /* Apply: the sheet stays */
    compress_wait(); cancel();
    assert(compressions==3 && (fake_nodes[child].meta.attributes&CIUKI_ATTR_COMPRESSED));   /* the folder, then its file */
    sheet("/Documents/CSub"); ui.dialog.items[33].value=0;
    struct du_event changed={.type=DU_EV_CHANGE,.id=ui.dialog.items[33].id}; ui.dialog.changed(&ui,&changed,ui.dialog.sheet_ctx);
    ui.dialog.focus=0; press(DU_KEY_ENTER);   /* OK of the sheet */
    assert(du_dialog_id(&ui)==429 && strstr(ui.dialog.text,"\n        uncompress\n"));
    ui.dialog.items[4].value=1; ui.dialog.items[5].value=0; press(DU_KEY_ENTER);   /* OK: this folder only */
    assert(!du_dialog_id(&ui) && !du_dialog_depth(&ui));   /* the sheet's OK closed it */
    compress_wait();
    assert(compressions==4 && (fake_nodes[child].meta.attributes&CIUKI_ATTR_COMPRESSED));   /* this folder only */
    int locked=fake_file("/Documents/Locked.bin",5,1); assert(locked>=0);
    sheet("/Documents/Locked.bin"); ui.dialog.items[33].value=1; apply(); compress_wait();
    assert(du_dialog_id(&ui) && strstr(ui.dialog.text,"Locked.bin")); du_dialog_close_all(&ui);
    puts("PASS fx-ntfswrite Compress attribute: shown only where the volume compresses, file and folder (with and without subfolders) on the worker, error reported");
    puts("PASS fx-nestdlg Confirm Attribute Changes: owned by the sheet, Cancel back to the sheet unchanged, OK applies with the choice (Apply keeps the sheet, OK closes it)");
    compress_progress_cases(argv[1]);
    /* fx-ntfsreparse: Properties of a junction shows its target ("Target:"
     * in the row of "Opens with:"), of another reparse point its tag; a
     * plain file never asks (fails on 25273361b: no target shown). */
    {
        app.file_link=file_link; link_calls=0;
        int junction=fake_create("/Documents/Games link",FM_DIR); assert(junction>=0);
        fake_nodes[junction].meta.attributes=CIUKI_FILE_ATTRIBUTE_REPARSE_POINT;
        int other=fake_file("/Documents/Deduplicated.bin",9,1); assert(other>=0);
        fake_nodes[other].meta.attributes=CIUKI_FILE_ATTRIBUTE_REPARSE_POINT|CIUKI_ATTR_ARCHIVE;
        sheet("/Documents/Games link");
        assert(link_calls==1 && !strcmp(app.property_reparse,"E:\\Games") && !strcmp(app.property_general[2],"E:\\Games"));
        assert(strstr(app.property_text,"\nTarget:\tE:\\Games")); cancel();
        sheet("/Documents/Deduplicated.bin");
        assert(link_calls==2 && !strcmp(app.property_reparse,"Reparse point 80000013") && strstr(app.property_text,"\nTarget:\tReparse point 80000013")); cancel();
        sheet("/Documents/Plain.txt"); assert(link_calls==2 && !app.property_reparse[0] && !strstr(app.property_text,"Target:")); cancel();
        files_test_wait(&app);
        assert(!fake_vfs.rmdir(fake_vfs.ctx,"/Documents/Games link") && !fake_vfs.unlink(fake_vfs.ctx,"/Documents/Deduplicated.bin"));
        app.file_link=NULL;
        puts("PASS fx-ntfsreparse Files Properties: a junction's target, another reparse point's tag");
    }
    compressible=0; app.compression_step=NULL; app.file_info=saved_info;
    files_test_wait(&app);
    assert(!fake_vfs.unlink(fake_vfs.ctx,"/Documents/Locked.bin") && !fake_vfs.unlink(fake_vfs.ctx,"/Documents/CSub/Child.txt") &&
           !fake_vfs.rmdir(fake_vfs.ctx,"/Documents/CSub") && !fake_vfs.unlink(fake_vfs.ctx,"/Documents/Compress me.txt"));
    files_destroy(&app); du_dialog_close(&ui); fake_assert_clean();
    deskprops_cases();
    puts("PASS G6 Properties: file/folder/drive, allocation, alias/dates, Cancel/Apply/OK, error retry, read-only, labels, Tools, Ctrl+Tab, hidden/system and raw totals; script Script page and .wsh");
    return 0;
}
