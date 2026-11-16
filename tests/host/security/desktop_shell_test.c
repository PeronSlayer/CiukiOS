/* SPDX-License-Identifier: MIT
 * Production desktop shell/folder workers over H04's real native syscalls,
 * FAT and retained-subject policy. Display/channels and the process-launch
 * boundary are adapters; the launched Files operation uses its real model.
 * The host kernel's syscall staging buffer is serialized at the VFS seam.
 */
#include "../desktop/fake.h"
#include "../../../apps/desktop/folder.h"
#include "../../../apps/libdeskui/deskui.h"
#include <assert.h>
#include <errno.h>
#include <pthread.h>
#include <time.h>

static struct desktop d;
static struct fm_vfs physical;
static char launched[DESK_ARG_MAX+1];
static int launch(struct desktop *desktop,const struct desk_program *program)
{
    assert(!strcmp(program->name,"files"));
    snprintf(launched,sizeof(launched),"%s",desktop->launch_arg ? desktop->launch_arg : "");
    return 100;
}
static pthread_mutex_t io_lock=PTHREAD_MUTEX_INITIALIZER;
#define IO(expr) do { pthread_mutex_lock(&io_lock); int result=(expr); pthread_mutex_unlock(&io_lock); return result; } while (0)
static int list(void *c,const char *p,unsigned f,fm_emit emit,void *a) { (void)c; IO(physical.list(physical.ctx,p,f,emit,a)); }
static int stat_path(void *c,const char *p,struct fm_meta *m) { (void)c; IO(physical.stat_path(physical.ctx,p,m)); }
static int make_dir(void *c,const char *p) { (void)c; IO(physical.mkdir(physical.ctx,p)); }
static int move(void *c,const char *p,const char *q) { (void)c; IO(physical.rename(physical.ctx,p,q)); }
static int remove_file(void *c,const char *p) { (void)c; IO(physical.unlink(physical.ctx,p)); }
static int remove_dir(void *c,const char *p) { (void)c; IO(physical.rmdir(physical.ctx,p)); }
static int open_file(void *c,const char *p,int w) { (void)c; IO(physical.open(physical.ctx,p,w)); }
static int read_file(void *c,int fd,void *p,unsigned n) { (void)c; IO(physical.read(physical.ctx,fd,p,n)); }
static int write_file(void *c,int fd,const void *p,unsigned n) { (void)c; IO(physical.write(physical.ctx,fd,p,n)); }
static int sync_file(void *c,int fd) { (void)c; IO(physical.sync(physical.ctx,fd)); }
static int close_file(void *c,int fd) { (void)c; IO(physical.close(physical.ctx,fd)); }
#undef IO
static struct fm_vfs fs={.list=list,.stat_path=stat_path,.mkdir=make_dir,.rename=move,.unlink=remove_file,
    .rmdir=remove_dir,.open=open_file,.read=read_file,.write=write_file,.sync=sync_file,.close=close_file};

static void key(int code) { desk_shell_key(&d,code,1); desk_shell_key(&d,code,0); }
static int expect_permission_retry;
static unsigned permission_retries;
static void settle(void)
{
    int answered_retry=0;
    for (unsigned k=0;k<5000;k++) {
        d.now_ns+=1000000; desk_folder_service(&d);
        struct desk_folder *f=d.sh.folder;
        if (!answered_retry && f->transfer && f->transfer->ui_view.retry_error) {
            int error=f->transfer->ui_view.retry_error;
            assert(expect_permission_retry && (error==EACCES || error==EPERM));
            assert(f->dialog && du_dialog_id(f->dialog)>0);
            /* Acknowledge the real Retry/Cancel dialog without retrying the
             * forbidden write or bypassing the worker's permission result. */
            answered_retry=1; permission_retries++;
            desk_folder_dialog_key(&d,DU_KEY_ESC,1);
            desk_folder_dialog_key(&d,DU_KEY_ESC,0);
        }
        if (!desk_folder_busy(&d) && !d.sh.folder->queued && !d.sh.folder->command) return;
        struct timespec pause={0,1000000}; nanosleep(&pause,NULL);
    }
    assert(!"desktop worker timeout");
}
static void close_messages(void)
{
    for (int i=0;i<DESK_CLIENTS;i++) if (d.clients[i].internal) desk_drop_client(&d,i);
    d.sh.message_text[0]=0; d.sh.message_title[0]=0;
}
static int named(const char *name)
{
    for (int i=3;i<d.sh.icon_count;i++) if (!strcmp(d.sh.icons[i].label,name)) return i;
    return -1;
}
static void select_icon(int k)
{
    assert(k>=0); d.sh.icon_selected=k; d.focus=-1;
    for (int i=0;i<d.sh.icon_count;i++) d.sh.icons[i].selected=i==k;
}
static void command(int op,int index)
{ desk_folder_command(&d,op,index<0 ? -1 : index-3,0,0); settle(); }
static int exists(const char *path)
{ struct fm_meta m; return !stat_path(NULL,path,&m); }
static void content(const char *path,const char *expected)
{
    char bytes[128]={0}; int fd=open_file(NULL,path,0); assert(fd>=0);
    int n=read_file(NULL,fd,bytes,sizeof(bytes)-1); assert(n==(int)strlen(expected));
    assert(!memcmp(bytes,expected,(size_t)n) && !close_file(NULL,fd));
}
static void create(const char *path,const char *text)
{
    int fd=open_file(NULL,path,1); assert(fd>=0);
    assert(write_file(NULL,fd,text,(unsigned)strlen(text))==(int)strlen(text));
    assert(!sync_file(NULL,fd) && !close_file(NULL,fd));
}
static void refresh(void) { command(DF_REFRESH,-1); }
/* All three rename entry points, then the real inline editor's commit. */
static void rename_item(const char *from,const char *to,unsigned entry,int refused)
{
    int k=named(from); assert(k>=3); select_icon(k);
    if (entry==0) key(DU_KEY_F2);
    else if (entry==1) {
        d.mouse_x=d.sh.icons[k].box.x+20; d.mouse_y=d.sh.icons[k].box.y+20;
        desk_shell_button(&d,CIUKI_BUTTON_RIGHT,1); desk_shell_button(&d,CIUKI_BUTTON_RIGHT,0);
        assert(d.sh.levels);
        struct sh_menu *m=&d.sh.menus[d.sh.levels-1]; int at=-1;
        for (int j=0;j<m->count;j++) if (m->items[j].action==SH_ACT_RENAME) at=(int)j;
        assert(at>=0); m->hot=at; key(DU_KEY_ENTER);
    } else {
        uint64_t wait=(uint64_t)d.sh.cfg.double_click_ms*1000000ull;
        d.now_ns+=4*wait; d.mouse_x=d.sh.icons[k].box.x+d.sh.icons[k].box.w/2; d.mouse_y=d.sh.icons[k].box.y+60;
        desk_shell_button(&d,CIUKI_BUTTON_LEFT,1); desk_shell_button(&d,CIUKI_BUTTON_LEFT,0);
        assert(d.sh.rename_click_ns); d.now_ns+=wait+1; desk_shell_tick(&d);
    }
    struct desk_folder *f=d.sh.folder; assert(f->editing==k-3);
    snprintf(f->edit,sizeof(f->edit),"%s",to); f->cursor=(unsigned)strlen(f->edit); f->select_all=0;
    key(DU_KEY_ENTER); if (d.sh.confirm) key(DU_KEY_ENTER); settle();
    if (refused) { assert(d.sh.message_text[0] && named(from)>=3 && named(to)<0); close_messages(); key(DU_KEY_ESC); }
    else assert(named(to)>=3 && !d.sh.message_text[0]);
}
static void ctrl(int code)
{ desk_shell_key(&d,0x1d,1); key(code); desk_shell_key(&d,0x1d,0); settle(); }

void test_desktop_shell(const struct fm_vfs *policy,const char *home,int administrator)
{
    physical=*policy; fake_reset(); desk_init(&d,&fake_ops,1024,768);
    d.pixels=calloc(1024*768,4); assert(d.pixels); d.icon=du_icon_argb;
    d.launch=launch; d.program_count=1;
    snprintf(d.programs[0].name,sizeof(d.programs[0].name),"files");
    snprintf(d.programs[0].path,sizeof(d.programs[0].path),"/Programs/files");
    snprintf(d.sh.profile.desktop,sizeof(d.sh.profile.desktop),"%s/Documents/Desktop",home);
    snprintf(d.sh.profile.documents,sizeof(d.sh.profile.documents),"%s/Documents",home);
    desk_shell_enable(&d); assert(!desk_folder_init(&d,&fs)); refresh();
    const char *lc=getenv("LC_MESSAGES"); int italian=lc && !strncmp(lc,"it",2);
    const char *new_text=italian ? "Nuovo documento di testo.txt" : "New Text Document.txt";
    const char *new_folder=italian ? "Nuova cartella" : "New Folder";
    char path[FM_PATH],dest[FM_PATH],original[FM_PATH];
    command(DF_TEXT,-1); assert(named(new_text)>=3); key(DU_KEY_ESC);
    rename_item(new_text,"Letter.txt",0,0);
    rename_item("Letter.txt","letter.TXT",1,0);
    rename_item("letter.TXT","Letter final.txt",2,0);
    rename_item("Letter final.txt","bad:name.txt",0,1);
    ctrl(0x2c); assert(named("letter.TXT")>=3); /* Ctrl+Z */
    command(DF_FOLDER,-1); assert(named(new_folder)>=3); key(DU_KEY_ESC);
    rename_item(new_folder,"Projects",0,0);
    rename_item("Leggimi.txt","Readme.txt",1,0);
    rename_item("Readme.txt","Leggimi.txt",0,0);
    rename_item("Quake III Arena Demo","Quake",0,1);
    assert(exists("/Documents/Desktop/Quake III Arena Demo"));

    snprintf(path,sizeof(path),"%s/letter.TXT",d.sh.profile.desktop);
    /* Properties opens the production shell message with actual name,
     * location and size. No direct stat substitutes for this command. */
    command(DF_PROPERTIES,named("letter.TXT"));
    assert(!strcmp(d.sh.message_title,italian ? "Proprietà" : "Properties"));
    assert(strstr(d.sh.message_text,"letter.TXT") && strstr(d.sh.message_text,italian ? "Dimensioni:" : "Size:"));
    close_messages();
    /* Copy/cut/paste, including the desktop's persistent clipboard. */
    select_icon(named("letter.TXT")); ctrl(0x2e); /* Ctrl+C */
    snprintf(dest,sizeof(dest),"%s/Projects",d.sh.profile.desktop);
    command(DF_PASTE_INTO,named("Projects"));
    snprintf(original,sizeof(original),"%s/letter.TXT",dest); assert(exists(original) && exists(path));
    /* Files -> desktop and desktop -> Files both use the actual shell's
     * captured drop objects and transfer worker. */
    snprintf(original,sizeof(original),"%s/Documents/inbound.txt",home); create(original,"transfer content");
    char *sources[]={original}; assert(!desk_folder_transfer(&d,sources,1,d.sh.profile.desktop,FM_EFFECT_COPY,0,0,0,0)); settle();
    snprintf(path,sizeof(path),"%s/inbound.txt",d.sh.profile.desktop); content(path,"transfer content"); content(original,"transfer content");
    sources[0]=path; snprintf(dest,sizeof(dest),"%s/Documents/Music",home);
    assert(!desk_folder_transfer(&d,sources,1,dest,FM_EFFECT_MOVE,0,0,0,0)); settle();
    assert(!exists(path)); snprintf(dest,sizeof(dest),"%s/Documents/Music/inbound.txt",home); content(dest,"transfer content");
    sources[0]=dest; assert(!desk_folder_transfer(&d,sources,1,d.sh.profile.desktop,FM_EFFECT_COPY,0,0,0,0)); settle();
    select_icon(named("inbound.txt")); ctrl(0x2d); /* Ctrl+X */
    command(DF_PASTE_INTO,named("Projects")); assert(!exists(path));
    snprintf(path,sizeof(path),"%s/Projects/inbound.txt",d.sh.profile.desktop); content(path,"transfer content");

    command(DF_SHORTCUT,-1); struct desk_folder *f=d.sh.folder; assert(f->wizard==1);
    snprintf(f->shortcut_target,sizeof(f->shortcut_target),"%s",original);
    desk_folder_shortcut_action(&d,3); settle(); assert(f->wizard==2);
    snprintf(f->shortcut_name,sizeof(f->shortcut_name),"Document shortcut"); desk_folder_shortcut_action(&d,3); settle();
    assert(!f->wizard && named("Document shortcut.lnk")>=3);
    /* Send To > Desktop and Paste Shortcut use the same production link
     * transfer command as a Files source's LINK drop. */
    sources[0]=original; assert(!desk_folder_transfer(&d,sources,1,d.sh.profile.desktop,FM_EFFECT_LINK,0,0,0,0)); settle();
    assert(named("Shortcut to inbound.txt.lnk")>=3 || named("Collegamento a inbound.txt.lnk")>=3);

    /* The real desktop Send To menu must hand Files the captured physical
     * selection. Consume that actual manifest as Files does, then execute
     * its production Desktop destination operation against the same policy. */
    int selected=named("letter.TXT"); select_icon(selected); launched[0]=0;
    d.mouse_x=d.sh.icons[selected].box.x+20; d.mouse_y=d.sh.icons[selected].box.y+20;
    desk_shell_button(&d,CIUKI_BUTTON_RIGHT,1); desk_shell_button(&d,CIUKI_BUTTON_RIGHT,0);
    assert(d.sh.levels); struct sh_menu *send=&d.sh.menus[d.sh.levels-1]; int send_at=-1;
    for(int j=0;j<send->count;j++) if(send->items[j].action==SH_ACT_FILES_ACTION && send->items[j].arg==FILES_SEND_TO) send_at=j;
    assert(send_at>=0); send->hot=send_at; key(DU_KEY_ENTER); settle();
    unsigned action=0; char manifest[FM_PATH];
    assert(sscanf(launched,"--file-action=%u:@%1023s",&action,manifest)==2 && action==FILES_SEND_TO);
    char **selection=NULL; unsigned count=0;
    assert(!fm_shell_selection_read(&fs,manifest,&selection,&count) && count==1);
    snprintf(path,sizeof(path),"%s/letter.TXT",d.sh.profile.desktop); assert(!strcmp(selection[0],path));
    struct fm_model *files=calloc(1,sizeof(*files)); assert(files); fm_init(files,&fs);
    assert(!fm_navigate(files,d.sh.profile.desktop) && !fm_link_selection(files,selection,count));
    fm_destroy(files); free(files);
    for(unsigned j=0;j<count;j++) free(selection[j]); free(selection); assert(!remove_file(NULL,manifest));
    refresh(); assert(named("Shortcut to letter.TXT.lnk")>=3 || named("Collegamento a letter.TXT.lnk")>=3);

    snprintf(path,sizeof(path),"%s/letter.TXT",d.sh.profile.desktop);
    select_icon(named("letter.TXT")); key(DU_KEY_DELETE); settle(); assert(d.sh.confirm); key(DU_KEY_ENTER); settle(); assert(!exists(path));
    command(DF_UNDO,-1); assert(exists(path));
    /* Denied class: protected program anchor and another user's profile.
     * Assert exact source bytes and absence of every requested target. */
    snprintf(original,sizeof(original),"%s/Documents/denied.txt",home); create(original,"unchanged"); sources[0]=original;
    expect_permission_retry=1;
    assert(!desk_folder_transfer(&d,sources,1,"/System/Services",FM_EFFECT_MOVE,0,0,0,0)); settle();
    expect_permission_retry=0; assert(permission_retries);
    assert(d.sh.message_text[0] && !exists("/System/Services/denied.txt")); close_messages(); content(original,"unchanged");
    if (!administrator) {
        expect_permission_retry=1;
        assert(!desk_folder_transfer(&d,sources,1,"/Windows/Profiles/u000003e8/Documents/Desktop",FM_EFFECT_COPY,0,0,0,0)); settle();
        expect_permission_retry=0;
        assert(d.sh.message_text[0]); close_messages(); content(original,"unchanged");
    }
    expect_permission_retry=1;
    select_icon(named("Quake III Arena Demo")); key(DU_KEY_DELETE); settle(); if (d.sh.confirm) key(DU_KEY_ENTER); settle();
    expect_permission_retry=0;
    assert(d.sh.message_text[0] && exists("/Documents/Desktop/Quake III Arena Demo")); close_messages();
    content("/Documents/Desktop/Quake III Arena Demo/witness.txt","protected bytes");
    refresh(); assert(named("Projects")>=3 && named("letter.TXT")>=3);
    /* Arrange and refresh are driven by the desktop's background menu. */
    d.mouse_x=900; d.mouse_y=600; desk_shell_button(&d,CIUKI_BUTTON_RIGHT,1); desk_shell_button(&d,CIUKI_BUTTON_RIGHT,0);
    assert(d.sh.levels); struct sh_menu *menu=&d.sh.menus[d.sh.levels-1]; int at=-1;
    for (int j=0;j<menu->count;j++) if (menu->items[j].action==SH_ACT_ARRANGE) at=(int)j;
    assert(at>=0); menu->hot=at; key(DU_KEY_ENTER); refresh();
    close_messages(); desk_folder_destroy(&d); desk_render_release(&d); free(d.pixels); d.pixels=NULL;
    assert(!fake_live());
    printf("PASS production shell/policy %s %s: F2/menu/slow rename, new folder/text/shortcut, Properties, copy/cut/paste, Files drops, Send To, recycle/restore, arrange/refresh, denied operations preserve bytes\n",
        administrator ? "administrator" : "standard",italian ? "it" : "en");
}
