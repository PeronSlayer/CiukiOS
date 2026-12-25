/* SPDX-License-Identifier: MIT -- G8 real input/dialogs and partial redraw. */
#include "fake_vfs.h"
#include "../../../apps/files/app.h"
#include "../../../apps/w32srv/registry.h"
#include <assert.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
static int raw_navigate(struct files_app *a,const char *p) { return files_navigate(a,p); }
#include "files_wait.h"
static struct files_app app;
static struct du_ui ui;
static struct wr_server registry;
static uint32_t *pixels,*reference;
static unsigned frames,launches;
static int spawn_error;
static const char *frame_directory;
static char launched[260],argument[1040],argument2[1040];
/* fx-hostfix: the transfer worker (Send To Mail Recipient, fm_mail_client) and
 * the UI thread both reach the registry. The production transport serializes
 * every exchange with transport_lock (apps/files/registry_transport.c) and
 * w32srv answers one request at a time; this in-process server does the same. */
static pthread_mutex_t exchange_lock=PTHREAD_MUTEX_INITIALIZER;
static uint32_t exchange(const void *in,uint32_t n,void *out,uint32_t cap,uint32_t *used)
{ size_t count=0; pthread_mutex_lock(&exchange_lock); uint32_t e=wr_dispatch(&registry,42,in,n,out,cap,&count); pthread_mutex_unlock(&exchange_lock); *used=(uint32_t)count; return e; }
static int spawn_test(struct files_app *a,const char *program,char *const argv[])
{ (void)a; launches++; snprintf(launched,sizeof(launched),"%s",program); snprintf(argument,sizeof(argument),"%s",argv[1]?argv[1]:""); snprintf(argument2,sizeof(argument2),"%s",argv[1] && argv[2]?argv[2]:""); return spawn_error?spawn_error:7; }
static void frame(void)
{
    du_render(&ui); memcpy(reference,pixels,760*520*4); ui.dirty=1; du_render(&ui);
    if (memcmp(reference,pixels,760*520*4)) fprintf(stderr,"redraw mismatch frame=%u dialog=%d focus=%d popup=%u\n",frames,du_dialog_id(&ui),ui.dialog.focus,ui.popup_count);
    assert(!memcmp(reference,pixels,760*520*4)); assert(pixels[760*520]==0x1234abcdu); frames++;
    int id=du_dialog_id(&ui);
    if (id>=240 && id<=246) {
        char path[1100]; snprintf(path,sizeof(path),"%s/g8-dialog-%d.xrgb",frame_directory,id);
        FILE *f=fopen(path,"wb"); assert(f && fwrite(pixels,4,760*520,f)==760*520 && !fclose(f));
    }
}
static void settle(void)
{
    for (unsigned i=0;app.job_active || app.reading;i++) {
        assert(i<5000); ui.now+=10000000;
        du_tick(&ui,ui.now); files_test_wait(&app);
        struct timespec pause={.tv_sec=0,.tv_nsec=1000000}; nanosleep(&pause,NULL);
    }
    frame();
}
static void event(int type,int id,int index,const char *text)
{ struct du_event e={.type=type,.id=id,.index=index,.text=text}; files_event(&ui,&e,&app); frame(); }
static void action(int id) { du_menu_close(&ui); event(DU_EV_ACTIVATE,id,0,NULL); }
static void key(int code)
{
    struct ciuki_input_event e={.type=CIUKI_INPUT_KEY,.code=code,.value=1,.monotonic_ns=ui.now+20000000};
    du_input(&ui,&e); e.value=0; du_input(&ui,&e); files_test_wait(&app); frame();
}
static void select_name(const char *name)
{
    assert(!files_navigate(&app,"/work")); assert(fm_select_name(&app.model,name,0)>=0);
    files_update(&app); frame();
}
static void accept(void) { key(DU_KEY_ENTER); settle(); }
static void cancel(void) { key(DU_KEY_ESC); settle(); }
static void choose_dest(void)
{
    /* G16 Browse for Folder: select "dest" in the tree, then OK. */
    assert(ui.dialog.kind==DU_DLG_FOLDER);
    struct du_widget *tree=NULL;
    for (unsigned i=0;i<ui.dialog.count;i++) if (ui.dialog.items[i].kind==DU_TREE) tree=&ui.dialog.items[i];
    assert(tree);
    int row=-1;
    for (unsigned i=0;i<tree->count;i++) if (!strcmp(tree->items[i].text[0],"dest")) row=(int)i;
    assert(row>=0);
    struct du_event pick={.type=DU_EV_SELECT,.id=tree->id,.index=row};
    ui.dialog.on_event(&ui,&pick);
    ui.dialog.focus=0; accept();   /* the OK button */
}
static unsigned mail_cleanup_calls;
static char mail_replacement[FM_PATH],mail_created_path[FM_PATH];
static int mail_output_fd=-1;
static int mail_failure_open(void *ctx,const char *path,int make)
{
    (void)ctx;int fd=fake_vfs.open(fake_vfs.ctx,path,make);
    if(make && fd>=0 && (strstr(path,"/Message-") || strstr(path,"/selection-"))) {
        mail_output_fd=fd;snprintf(mail_created_path,sizeof(mail_created_path),"%s",path);
    }
    return fd;
}
static int mail_failed_write(void *ctx,int fd,const void *bytes,unsigned n)
{ (void)ctx;return fd==mail_output_fd?-EIO:fake_vfs.write(fake_vfs.ctx,fd,bytes,n); }
static int mail_replace_on_cleanup(void *ctx,const char *path)
{
    (void)ctx;int e=fake_vfs.unlink(fake_vfs.ctx,path);
    if(strcmp(path,mail_created_path))return e;
    mail_cleanup_calls++;
    if(mail_cleanup_calls==1) {
        assert(!e);snprintf(mail_replacement,sizeof(mail_replacement),"%s",path);fake_file(path,9,201);
    }
    return e;
}
static void mail_frame(int mapi,const char *failure)
{
    char path[1100];snprintf(path,sizeof(path),"%s/g8-dialog-mail-%s-%s.xrgb",frame_directory,mapi?"mapi":"native",failure);
    FILE *f=fopen(path,"wb");assert(f && fwrite(pixels,4,760*520,f)==760*520 && !fclose(f));
}
/* Fresh-process replay: every exclusive candidate really exists. Keeping this
 * tree small also exercises the exact 128-name limit without enlarging VFS. */
static int mail_creation_replay(const char *directory,int mapi)
{
    frame_directory=directory;setvbuf(stdout,NULL,_IONBF,0);
    struct wr_io io;wr_posix_io(&io,directory);assert(wr_init(&registry,&io,0));fm_registry_exchange=exchange;
    fake_reset();
    static const char *const dirs[]={"/Programs","/system","/system/settings","/Documents",
        "/Documents/Desktop","/Documents/Mail Drafts",FM_SENDTO,"/work"};
    for(unsigned i=0;i<sizeof(dirs)/sizeof(dirs[0]);i++)assert(fake_create(dirs[i],FM_DIR)>=0);
    fake_file("/work/a.txt",12,11);
    int provider=fake_file("/Programs/mail",4,1);memcpy(fake_nodes[provider].data,"\177ELF",4);
    assert(!fm_registry_root_set(W32R_HKLM,"Software\\Clients\\Mail","","Creation Test"));
    if(mapi)assert(!fm_registry_root_set(W32R_HKLM,"Software\\Clients\\Mail\\Creation Test","DLLPath","C:\\Mail\\mapi.dll"));
    else assert(!fm_registry_root_set(W32R_HKLM,"Software\\Clients\\Mail\\Creation Test\\shell\\compose\\command","","\"/Programs/mail\" \"%1\""));
    pixels=calloc(760*520+1,4);reference=calloc(760*520,4);assert(pixels && reference);pixels[760*520]=0x1234abcd;
    du_init(&ui,pixels,760,520);app.spawn=spawn_test;assert(!files_setup(&app,&ui,&fake_vfs,"/work"));settle();
    char path[FM_PATH];
    for(unsigned i=1;i<=128;i++) {
        snprintf(path,sizeof(path),mapi?"/system/settings/selection-%u.dat":"/Documents/Mail Drafts/Message-%u.eml",i);
        fake_file(path,9,(unsigned char)i);
    }
    select_name("a.txt");unsigned previous=launches;action(FILES_SEND_TO);action(403);settle();
    assert(app.job.state==FM_FAILED && app.job.error==EEXIST && launches==previous);mail_frame(mapi,"collision");
    for(unsigned i=1;i<=128;i++) {
        snprintf(path,sizeof(path),mapi?"/system/settings/selection-%u.dat":"/Documents/Mail Drafts/Message-%u.eml",i);
        int node=fake_lookup(path);assert(node>=0);assert(fake_nodes[node].meta.size==9);
        for(unsigned j=0;j<9;j++)assert(fake_nodes[node].data[j]==(unsigned char)(i+j));
    }
    assert(fake_nodes[fake_lookup("/work/a.txt")].data[0]==11);fake_assert_clean();cancel();
    /* Retry after exhausted creation must work and dispatch only the new file. */
    select_name("a.txt");action(FILES_SEND_TO);action(403);settle();
    assert(app.job.state==FM_DONE && launches==previous+1 && fake_lookup(argument)>=0);
    assert(strstr(argument,mapi?"selection-129.dat":"Message-129.eml"));
    /* A failed creator already cleaned its output. Another operation can
     * claim the same name before the worker observes that failure. */
    for(unsigned i=1;i<=128;i++) {
        snprintf(path,sizeof(path),mapi?"/system/settings/selection-%u.dat":"/Documents/Mail Drafts/Message-%u.eml",i);
        assert(!fake_vfs.unlink(NULL,path));
    }
    app.model.fs.open=mail_failure_open;app.model.fs.write=mail_failed_write;app.model.fs.unlink=mail_replace_on_cleanup;
    previous=launches;select_name("a.txt");action(FILES_SEND_TO);action(403);settle();
    assert(app.job.state==FM_FAILED && app.job.error==EIO && launches==previous);
    int replacement=fake_lookup(mail_replacement);assert(replacement>=0 && mail_cleanup_calls==1);
    assert(fake_nodes[replacement].meta.size==9 && fake_nodes[replacement].data[0]==201);
    mail_frame(mapi,"partial");
    app.model.fs.open=fake_vfs.open;app.model.fs.write=fake_vfs.write;app.model.fs.unlink=fake_vfs.unlink;cancel();
    /* Conversely, a completed creation remains owned until dispatch. */
    spawn_error=-ENOEXEC;select_name("a.txt");action(FILES_SEND_TO);action(403);settle();
    assert(app.job.state==FM_DONE && launches==previous+1 && fake_lookup(argument)<0);
    assert(fake_lookup(mail_replacement)==replacement && fake_nodes[replacement].data[0]==201);
    mail_frame(mapi,"launch");spawn_error=0;cancel();
    files_destroy(&app);du_release(&ui);wr_destroy(&registry);fm_registry_exchange=NULL;fake_assert_clean();fake_reset();
    free(pixels);free(reference);
    printf("PASS Mail Recipient %s creation ownership: all 128 existing files/bytes survive, no dispatch on EEXIST, retry dispatches owned output, partial cleanup runs once, launch failure cleans owned output; %u frames equal full redraw\n",mapi?"Simple MAPI":"native",frames);
    return 0;
}
int main(int argc,char **argv)
{
    if(argc==3)return mail_creation_replay(argv[1],!strcmp(argv[2],"mapi"));
    assert(argc==2); frame_directory=argv[1]; setvbuf(stdout,NULL,_IONBF,0);
    struct wr_io io; wr_posix_io(&io,argv[1]); assert(wr_init(&registry,&io,0)); fm_registry_exchange=exchange;
    fake_image_tree(); fake_create("/work",FM_DIR); fake_create("/dest",FM_DIR); fake_create("/system/settings",FM_DIR);
    fake_create(FM_SENDTO,FM_DIR); fake_file("/work/a.txt",12,1); fake_file("/work/b.txt",9,2);
    int note=fake_file("/Programs/ciuknote",4,1),paint=fake_file("/Programs/paint",4,1);
    memcpy(fake_nodes[note].data,"\177ELF",4); memcpy(fake_nodes[paint].data,"\177ELF",4);
    pixels=calloc(760*520+1,4); reference=calloc(760*520,4); assert(pixels && reference); pixels[760*520]=0x1234abcd;
    du_init(&ui,pixels,760,520); app.spawn=spawn_test; assert(!files_setup(&app,&ui,&fake_vfs,"/work")); frame();
    files_open_document(&app,"/work/b.txt");assert(launches==1 && !strcmp(argument,"/work/b.txt"));
    frame();
    fake_create("/mnt",FM_DIR); fake_create("/mnt/d",FM_DIR); fake_create("/mnt/d/Program Files",FM_DIR);
    fake_file("/mnt/d/Program Files/Editor.exe",4,1);
    unsigned before_select=launches;
    assert(!files_select_target(&app,"D:\\Program Files\\editor.EXE")); settle();
    assert(!strcmp(app.model.path,"/mnt/d/Program Files") && fm_selected(&app.model,NULL)==1);
    assert(!strcmp(app.model.entries[app.model.active].name,"Editor.exe") && launches==before_select);
    assert(!files_select_target(&app,"D:\\Program Files\\..\\Program Files\\Editor.exe")); settle();
    assert(fm_selected(&app.model,NULL)==1 && !strcmp(app.model.entries[app.model.active].name,"Editor.exe"));
    assert(!files_select_target(&app,"/mnt/d/Program Files")); settle();
    assert(!strcmp(app.model.path,"/mnt/d") && !strcmp(app.model.entries[app.model.active].name,"Program Files"));
    assert(!files_select_target(&app,"C:\\")); settle();
    assert(!app.model.path[0] && fm_selected(&app.model,NULL)==1 && !strcmp(app.model.entries[app.model.active].name,"C:"));
    assert(!files_select_target(&app,"C:\\work\\a.txt")); settle();
    assert(fm_selected(&app.model,NULL)==1 && !strcmp(app.model.entries[app.model.active].name,"a.txt"));
    assert(files_select_target(&app,"D:relative.exe")==-EINVAL);
    assert(!files_select_target(&app,"/work/missing.exe")); settle(); assert(launches==before_select && !fm_selected(&app.model,NULL));
    assert(!files_select_target(&app,"/mnt/d/Program Files/Editor.exe"));
    assert(!raw_navigate(&app,"/work")); settle(); assert(!app.select_request[0] && !strcmp(app.model.path,"/work"));
    assert(!files_navigate(&app,"/work"));
    char *selected_paths[]={"/work/a.txt","/work/b.txt"}; static char manifest[FM_PATH];
    assert(!fm_shell_selection_write(&fake_vfs,selected_paths,2,manifest));
    assert(!fm_shell_selection_read(&fake_vfs,manifest,&app.shell_paths,&app.shell_count)); assert(!fake_vfs.unlink(NULL,manifest));
    assert(!raw_navigate(&app,"/work")); files_shell_action(&app,FILES_COPY_TO,NULL); files_test_wait(&app);
    assert(fm_selected(&app.model,NULL)==2 && ui.dialog.kind==DU_DLG_FOLDER); choose_dest();
    assert(fake_lookup("/dest/a.txt")>=0 && fake_lookup("/dest/b.txt")>=0); action(FILES_UNDO); settle();
    assert(fake_lookup("/dest/a.txt")<0 && fake_lookup("/dest/b.txt")<0);
    action(FILES_NEW_BITMAP); settle(); assert(fake_lookup("/work/New Bitmap Image.bmp")>=0);
    select_name("a.txt"); action(FILES_SHORTCUT); settle(); assert(fake_lookup("/work/Shortcut to a.txt.lnk")>=0);
    assert(!fm_clipboard(&app.model,0) && !fm_clipboard_save(&app.model));
    action(FILES_PASTE_SHORTCUT); settle(); assert(fake_lookup("/work/Shortcut to a.txt (2).lnk")>=0);
    action(FILES_NEW_SHORTCUT); assert(du_dialog_id(&ui)==241);
    ui.dialog.focus=5; key(DU_KEY_ENTER); assert(ui.dialog.kind==DU_DLG_OPEN);
    for (unsigned i=0;i<ui.dialog.count;i++) if (ui.dialog.items[i].id==-4000) du_set_text(&ui.dialog.items[i],"/work/b.txt");
    key(DU_KEY_ENTER); assert(du_dialog_id(&ui)==241 && strstr(ui.dialog.items[4].text,"/work/b.txt"));
    du_set_text(&ui.dialog.items[4],"\"/work/b.txt\""); accept();
    assert(ui.dialog.kind && ui.dialog.items[5].hidden);
    du_set_text(&ui.dialog.items[4],"bad/name"); accept();
    /* fx-nestdlg: the error is a message box owned by the wizard, which stays below it with the focus on the name. */
    assert(ui.dialog.kind==DU_DLG_MESSAGE && du_dialog_depth(&ui)==1 && du_dialog_level(&ui,0)->id==241 && strstr(ui.dialog.text,"Cannot create the shortcut"));
    du_dialog_close(&ui); assert(du_dialog_id(&ui)==241 && !du_dialog_depth(&ui) && ui.dialog.focus==4);
    ui.dialog.focus=2; accept(); assert(!ui.dialog.items[5].hidden && strstr(ui.dialog.items[4].text,"b.txt"));
    ui.dialog.focus=0; accept();
    du_set_text(&ui.dialog.items[4],"Named shortcut"); accept(); settle(); assert(fake_lookup("/work/Named shortcut.lnk")>=0);
    select_name("Shortcut to a.txt.lnk"); event(DU_EV_OPEN,107,(int)app.model.active,NULL);
    assert(launches && !strcmp(launched,"/Programs/ciuknote") && !strcmp(argument,"/work/a.txt"));
    /* FM-32: Quick View starts /Programs/quickview with the selected file (C_QUICKVIEW of apps/files/app.c). */
    { unsigned before=launches; select_name("a.txt"); action(370);
      assert(launches==before+1 && !strcmp(launched,"/Programs/quickview") && !strcmp(argument,"/work/a.txt")); }
    select_name("a.txt"); action(FILES_COPY_TO); choose_dest(); assert(fake_lookup("/dest/a.txt")>=0);
    action(FILES_UNDO); settle(); assert(fake_lookup("/dest/a.txt")<0);
    select_name("b.txt"); action(FILES_MOVE_TO); choose_dest(); assert(fake_lookup("/work/b.txt")<0 && fake_lookup("/dest/b.txt")>=0);
    action(FILES_UNDO); settle(); assert(fake_lookup("/work/b.txt")>=0 && fake_lookup("/dest/b.txt")<0);
    assert(!app.undo_available && du_get(&ui,FILES_UNDO)->disabled);
    action(FILES_UNDO); settle(); assert(!du_dialog_id(&ui)); /* one-level Undo is exhausted */
    select_name("a.txt"); action(FILES_COPY_TO); cancel(); assert(fake_lookup("/dest/a.txt")<0);
    action(FILES_OPEN_WITH); assert(du_dialog_id(&ui)==242);
    ui.dialog.focus=2; key(DU_KEY_ENTER); assert(du_dialog_id(&ui)==243);
    du_set_text(&ui.dialog.items[5],"paint"); ui.dialog.focus=5; accept();
    assert(du_dialog_id(&ui)==242 && !strcmp(ui.dialog.items[3].text,"/Programs/paint"));
    cancel(); action(FILES_OPEN_WITH);
    du_set_text(&ui.dialog.items[3],"/Programs/paint"); ui.dialog.items[4].value=0; ui.dialog.focus=0; accept();
    assert(!strcmp(launched,"/Programs/paint"));
    static struct desk_launch_record r; assert(!fm_association("/work/a.txt",NULL,&r) && !strcmp(r.target,"/Programs/ciuknote"));
    action(FILES_OPEN_WITH); du_set_text(&ui.dialog.items[3],"/Programs/paint"); ui.dialog.items[4].value=1; ui.dialog.focus=0; accept();
    assert(!fm_association("/work/a.txt",NULL,&r) && !strcmp(r.target,"/Programs/paint"));
    /* fx-openwith round 2: a program the list names applies its registered command template (Applications\<name>\shell\open\command):
     * its own switches, the position of %1 and, for a Win32 program, the quoted "%1" as the full Win32 path. A program typed or
     * browsed gets the file as its only argument, in the same spelling. */
    fake_file("/Programs/viewtool.exe",4,1);
    assert(!fm_registry_set("Applications\\viewtool.exe\\shell\\open\\command","","\"C:\\Programs\\viewtool.exe\" /view \"%1\" /quick"));
    action(FILES_OPEN_WITH); assert(du_dialog_id(&ui)==242);
    { int row=-1; for (unsigned w=0;w<ui.dialog.count && row<0;w++) if (ui.dialog.items[w].id==4802)
          for (unsigned i=0;i<ui.dialog.items[w].count;i++) if (!strcmp(ui.dialog.items[w].items[i].text[0],"viewtool.exe")) row=(int)i;
      assert(row>=0);
      struct du_event pick={.type=DU_EV_SELECT,.id=4802,.index=row}; ui.dialog.changed(&ui,&pick,ui.dialog.sheet_ctx);
      assert(!strcmp(ui.dialog.items[3].text,"/Programs/viewtool.exe")); }
    ui.dialog.items[4].value=0; ui.dialog.focus=0; { unsigned before=launches; accept();
      assert(launches==before+1 && !strcmp(launched,"/Programs/viewtool.exe") && !strcmp(argument,"/view") && !strcmp(argument2,"C:\\work\\a.txt")); }
    fake_file("/Programs/plain.exe",4,1);   /* no Applications key names it */
    action(FILES_OPEN_WITH); du_set_text(&ui.dialog.items[3],"/Programs/plain.exe"); ui.dialog.items[4].value=0; ui.dialog.focus=0;
    { unsigned before=launches; accept(); assert(launches==before+1 && !strcmp(launched,"/Programs/plain.exe") && !strcmp(argument,"C:\\work\\a.txt") && !argument2[0]); }
    /* fx-explorer: the File Types tab lists real HKCR entries on the worker
     * and delegates Edit/New to the same action/icon editor. */
    action(310); assert(du_dialog_id(&ui)==204); ui.dialog.items[3].active=2;
    struct du_event tab={.type=DU_EV_SELECT,.id=ui.dialog.items[3].id};
    ui.dialog.changed(&ui,&tab,ui.dialog.sheet_ctx); settle();
    int text_type=-1;
    for (unsigned i=0;i<ui.dialog.items[21].count;i++)
        if (!strcmp(ui.dialog.items[21].items[i].text[1],".txt")) text_type=(int)i;
    assert(text_type>=0); ui.dialog.items[21].active=(unsigned)text_type;
    ui.dialog.focus=19; key(DU_KEY_ENTER);
    assert(du_dialog_id(&ui)==244 && !strcmp(ui.dialog.items[5].text,".txt")); cancel();
    action(310); ui.dialog.items[3].active=2; ui.dialog.changed(&ui,&tab,ui.dialog.sheet_ctx); settle();
    ui.dialog.focus=22; key(DU_KEY_ENTER); assert(du_dialog_id(&ui)==244 && !strcmp(ui.dialog.items[5].text,"."));
    du_set_text(&ui.dialog.items[5],".fxexplorer"); du_set_text(&ui.dialog.items[6],"Explorer test type");
    ui.dialog.focus=0; accept(); assert(!fm_filetype_remove(".fxexplorer"));
    puts("PASS fx-explorer File Types: real HKCR list, selected Edit, New independent type, shared actions/icon editor and removal");
    /* fx-explorer: Windows 98's Edit File Type: the Actions list with New,
     * Edit (application and DDE), Remove and Set Default, saved to HKCR. */
    action(FILES_TYPES); assert(du_dialog_id(&ui)==244 && ui.dialog.items[8].count>=1);
    du_set_text(&ui.dialog.items[6],"Ciuki edited text"); du_set_text(&ui.dialog.items[7],"C:\\Windows\\Paint.exe,2");
    ui.dialog.items[13].value=0;
    ui.dialog.focus=9; key(DU_KEY_ENTER); assert(du_dialog_id(&ui)==245 && !ui.dialog.items[2].text[0] && ui.dialog.items[5].disabled);
    du_set_text(&ui.dialog.items[2],"&Edit"); du_set_text(&ui.dialog.items[3],"\"/Programs/ciuknote\" \"%1\""); ui.dialog.items[4].value=1;
    du_set_text(&ui.dialog.items[5],"[Open(\"%1\")]");du_set_text(&ui.dialog.items[6],"FM2SERVER");
    du_set_text(&ui.dialog.items[7],"[First(\"%1\")]");du_set_text(&ui.dialog.items[8],"System");
    ui.dialog.focus=0;accept();assert(du_dialog_id(&ui)==244 && !strcmp(ui.dialog.items[6].text,"Ciuki edited text"));
    int edit_row=-1;
    for (unsigned i=0;i<ui.dialog.items[8].count;i++) if (!strcmp(ui.dialog.items[8].items[i].text[0],"Edit")) edit_row=(int)i;
    assert(edit_row>=0);
    ui.dialog.items[8].active=(unsigned)edit_row; ui.dialog.focus=12; key(DU_KEY_ENTER);
    assert(strstr(ui.dialog.items[8].items[edit_row].text[0],"(default)"));
    ui.dialog.focus=9; key(DU_KEY_ENTER); du_set_text(&ui.dialog.items[2],"&Compile"); du_set_text(&ui.dialog.items[3],"\"/Programs/tcc\" \"%1\"");
    ui.dialog.focus=0;accept();assert(du_dialog_id(&ui)==244);
    ui.dialog.focus=9; key(DU_KEY_ENTER); du_set_text(&ui.dialog.items[2],"Compile"); du_set_text(&ui.dialog.items[3],"x");
    /* fx-nestdlg: "already exists" is a message box owned by the action dialog, which stays below it. */
    unsigned action_depth=du_dialog_depth(&ui);
    ui.dialog.focus=0;accept();assert(ui.dialog.kind==DU_DLG_MESSAGE && du_dialog_depth(&ui)==action_depth+1 && du_dialog_level(&ui,action_depth)->id==245 && strstr(ui.dialog.text,"already exists"));
    accept(); assert(du_dialog_id(&ui)==245 && du_dialog_depth(&ui)==action_depth); cancel(); assert(du_dialog_id(&ui)==244);
    ui.dialog.focus=9; key(DU_KEY_ENTER); du_set_text(&ui.dialog.items[2],"&Print"); du_set_text(&ui.dialog.items[3],"\"/Programs/ciuknote\" /p \"%1\"");
    ui.dialog.focus=0;accept();assert(du_dialog_id(&ui)==244);
    ui.dialog.focus=0;accept();
    struct fm_filetype *type=calloc(1,sizeof(*type)); assert(type); strcpy(type->extension,".txt"); assert(!fm_filetype_get(type));
    assert(!strcmp(type->description,"Ciuki edited text") && !strcmp(type->verb,"edit") && (type->edit_flags&0x10000));
    assert(!strcmp(type->dde[1].command,"[Open(\"%1\")]") && !strcmp(type->dde[1].application,"FM2SERVER") && !strcmp(type->dde[1].ifexec,"[First(\"%1\")]") && !strcmp(type->dde[1].topic,"System"));
    assert(type->verb_count==1 && !strcmp(type->verbs[0].name,"Compile") && !strcmp(type->verbs[0].label,"&Compile"));
    assert(!fm_association("/work/a.txt","Compile",&r) && !strcmp(r.target,"/Programs/tcc"));
    assert(!fm_association("/work/a.txt","print",&r) && strstr(r.arguments,"/p"));
    struct fm_verb_name verbs[8]; int verb_count=fm_type_verbs("/work/a.txt",verbs,8);
    assert(verb_count>=4 && !strcmp(verbs[0].name,"edit"));
    /* The shortcut menu lists the type's actions; choosing one runs it. */
    select_name("a.txt"); struct du_event context={.type=DU_EV_CONTEXT,.id=107,.index=(int)app.model.active,.x=200,.y=200};
    files_event(&ui,&context,&app); settle();
    int compile_item=0,print_item=0;
    for (unsigned i=0;i<app.popup_count;i++) if (app.popup[i].label && !strcmp(app.popup[i].label,"&Compile")) compile_item=app.popup[i].id;
    for (unsigned i=0;i<app.popup_count;i++) if (app.popup[i].label && !strcmp(app.popup[i].label,"&Print")) print_item=app.popup[i].id;
    assert(compile_item && print_item); du_menu_close(&ui); unsigned before_compile=launches; action(compile_item); settle();
    assert(launches==before_compile+1 && !strcmp(launched,"/Programs/tcc"));
    /* fx-rtfm round 4: a registration file's default item is Mer&ge, as Windows 98 shows the regfile open verb;
     * choosing it runs the Registry Editor with the file (which asks before merging); a text file keeps &Open. */
    {
        int merge_file=fake_file("/work/merge.reg",23,5),editor=fake_file("/Programs/regedit",4,1);
        memcpy(fake_nodes[editor].data,"\177ELF",4);
        select_name("merge.reg"); context.index=(int)app.model.active; files_event(&ui,&context,&app); settle();
        assert(app.popup_count && app.popup[0].label && !strcmp(app.popup[0].label,"Mer&ge") &&
               (app.popup[0].flags&DU_ITEM_DEFAULT));
        for (unsigned i=0;i<app.popup_count;i++) assert(!app.popup[i].label || strcmp(app.popup[i].label,"&Open"));
        int merge_item=app.popup[0].id; du_menu_close(&ui); unsigned before_merge=launches; action(merge_item); settle();
        assert(launches==before_merge+1 && !strcmp(launched,"/Programs/regedit") && !strcmp(argument,"/work/merge.reg"));
        fake_nodes[merge_file].live=0; fake_nodes[editor].live=0;
        select_name("a.txt"); context.index=(int)app.model.active; files_event(&ui,&context,&app); settle();
        assert(app.popup_count && !strcmp(app.popup[0].label,"&Open")); du_menu_close(&ui);
        puts("PASS fx-rtfm round 4 Files Merge: a .reg file's default item is Mer&ge and runs REGEDIT with the file");
    }
    /* A second session removes a saved custom action and a standard one. */
    action(FILES_TYPES); assert(du_dialog_id(&ui)==244);
    for (int round=0;round<2;round++) {
        int row=-1;
        for (unsigned i=0;i<ui.dialog.items[8].count;i++) if (!strcmp(ui.dialog.items[8].items[i].text[0],round ? "Print" : "Compile")) row=(int)i;
        assert(row>=0); ui.dialog.items[8].active=(unsigned)row; ui.dialog.focus=11; key(DU_KEY_ENTER);
    }
    ui.dialog.focus=0;accept();
    memset(type,0,sizeof(*type)); strcpy(type->extension,".txt"); assert(!fm_filetype_get(type) && !type->verb_count && !type->commands[2][0]);
    assert(fm_association("/work/a.txt","Compile",&r)==-ENOEXEC && fm_association("/work/a.txt","print",&r)==-ENOEXEC);
    memset(type->dde,0,sizeof(type->dde)); assert(!fm_filetype_set(type)); free(type);
    puts("PASS fx-explorer File Types actions: list, new/edit with DDE, set default, new verb, duplicate refused, saved removal, shortcut-menu verbs");
    char type_buffer[80]; assert(!strcmp(fm_type_name(&app.model.entries[app.model.active],type_buffer,sizeof(type_buffer)),"Ciuki edited text"));
    action(FILES_TYPES); ui.dialog.focus=3; key(DU_KEY_ENTER);
    assert(du_dialog_id(&ui)==244 && ui.dialog.items[5].text[0]=='.');
    du_set_text(&ui.dialog.items[5],".txt"); ui.dialog.focus=2; key(DU_KEY_ENTER);
    assert(!strcmp(ui.dialog.items[6].text,"Ciuki edited text")); cancel();
    /* A new extension must not overwrite .txt's loaded ProgID. */
    action(FILES_TYPES); du_set_text(&ui.dialog.items[5],".fm2"); du_set_text(&ui.dialog.items[6],"New independent type");
    ui.dialog.focus=0; accept();
    fake_file("/work/custom.fm2",1,1); action(25); settle(); app.model.hide_extensions=1; files_update(&app);
    select_name("custom.fm2"); assert(!strcmp(app.rows[app.model.active].text[0],"custom")); action(14);
    assert(!strcmp(du_get(&ui,109)->text,"custom")); du_set_text(du_get(&ui,109),"renamed"); key(DU_KEY_ENTER); settle();
    assert(fake_lookup("/work/renamed.fm2")>=0 && !du_dialog_id(&ui));
    assert(!fake_vfs.unlink(fake_vfs.ctx,"/work/renamed.fm2")); app.model.hide_extensions=0; action(25); settle();
    puts("PASS fx-explorer registered extension: real HKCR classification hides a custom suffix and inline rename preserves it");
    type=calloc(1,sizeof(*type)); assert(type); strcpy(type->extension,".txt"); assert(!fm_filetype_get(type));
    assert(!strcmp(type->description,"Ciuki edited text"));
    strcpy(type->extension,".fm2"); assert(!fm_filetype_get(type) && !strcmp(type->progid,"CiukiOS.fm2")); free(type);
    action(FILES_TYPES); du_set_text(&ui.dialog.items[5],".fm2"); ui.dialog.focus=4; key(DU_KEY_ENTER); settle();
    char removed[260]; assert(fm_registry_get(".fm2","",removed,sizeof(removed))==-ENOENT);
    select_name("a.txt"); action(FILES_OPEN_WITH);
    assert(du_dialog_id(&ui)==242 && ui.dialog.items[6].kind==DU_LISTVIEW && ui.dialog.items[6].count);
    assert(ui.dialog.changed);
    du_set_text(&ui.dialog.items[3],"/sentinel"); ui.dialog.focus=6; key(DU_KEY_DOWN);
    assert(ui.dialog.items[6].active<ui.dialog.items[6].count);
    const char *chosen=ui.dialog.items[6].items[ui.dialog.items[6].active].text[0];
    assert(chosen && *chosen);
    assert(!strncmp(ui.dialog.items[3].text,"/Programs/",10)); key(DU_KEY_ESC);
    select_name("a.txt"); action(FILES_SEND_TO); assert(ui.popup_count>=5); action(400); settle();
    assert(fake_lookup("/Documents/Desktop/Shortcut to a.txt.lnk")>=0);
    action(FILES_SEND_TO); action(401); settle(); assert(fake_lookup("/Documents/a.txt")>=0);
    char settings[128],documents_record[160];
    char *old_settings=getenv("CIUKI_SETTINGS") ? strdup(getenv("CIUKI_SETTINGS")) : NULL;
    assert(snprintf(settings,sizeof(settings),"%s/desktop.cfg",argv[1])<(int)sizeof(settings));
    assert(snprintf(documents_record,sizeof(documents_record),"%s/documents.target",argv[1])<(int)sizeof(documents_record));
    FILE *documents=fopen(documents_record,"wb"); assert(documents && fputs("/redirected\n",documents)>0 && !fclose(documents));
    fake_create("/redirected",FM_DIR); assert(!setenv("CIUKI_SETTINGS",settings,1));
    select_name("a.txt"); action(FILES_SEND_TO); action(401); settle(); assert(fake_lookup("/redirected/a.txt")>=0);
    assert(!remove(documents_record));
    if (old_settings) { assert(!setenv("CIUKI_SETTINGS",old_settings,1)); free(old_settings); } else assert(!unsetenv("CIUKI_SETTINGS"));

    struct fm_model *send=calloc(1,sizeof(*send)); assert(send); fm_init(send,&fake_vfs); strcpy(send->path,FM_SENDTO);
    r=(struct desk_launch_record){.label="Destination",.target="/dest",.show=1}; static char link[FM_PATH]; assert(!fm_shortcut(send,&r,link)); fm_destroy(send); free(send);
    /* fx-explorerperf round 5: six built-in targets (Compressed (zipped) Folder is the sixth); the folder's own entries follow */
    action(FILES_SEND_TO); assert(app.popup_count==7); action(406); settle(); assert(fake_lookup("/dest/a.txt")>=0);
    send=calloc(1,sizeof(*send)); assert(send); fm_init(send,&fake_vfs); strcpy(send->path,FM_SENDTO);
    r=(struct desk_launch_record){.label="Paint",.target="/Programs/paint",.show=1};
    assert(!fm_shortcut(send,&r,link)); fm_destroy(send); free(send);
    action(FILES_SEND_TO); assert(app.popup_count==8);
    int paint_action=0;
    for (unsigned i=0;i<app.popup_count;i++) if (strstr(app.popup[i].label,"Paint")) paint_action=app.popup[i].id;
    assert(paint_action); unsigned launch_count=launches; action(paint_action); settle();
    assert(launches==launch_count+1 && !strcmp(launched,"/Programs/paint") && !strcmp(argument,"/work/a.txt"));
    /* Native Briefcase and Mail Recipient run through the real worker and
     * toolkit. Reconciliation is observable data, rather than a copy label. */
    select_name("a.txt"); assert(fm_select_name(&app.model,"b.txt",1)>=0);
    action(FILES_SEND_TO); action(404); settle(); assert(du_dialog_id(&ui)==246 && ui.dialog.items[8].count==2);
    assert(fake_lookup("/Documents/Desktop/My Briefcase/a.txt")>=0 && fake_lookup("/Documents/Desktop/My Briefcase/b.txt")>=0);
    unsigned briefcase_a=0;for(unsigned i=0;i<ui.dialog.items[8].count;i++)if(!strcmp(ui.dialog.items[8].items[i].text[0],"a.txt"))briefcase_a=i;
    int oa=fake_lookup("/work/a.txt"),ba=fake_lookup("/Documents/Desktop/My Briefcase/a.txt");fake_nodes[oa].data[0]^=1;
    ui.dialog.items[8].active=briefcase_a;ui.dialog.focus=0;accept();ba=fake_lookup("/Documents/Desktop/My Briefcase/a.txt");assert(du_dialog_id(&ui)==246 && fake_nodes[oa].data[0]==fake_nodes[ba].data[0]);
    fake_nodes[oa].data[1]^=1;fake_nodes[ba].data[2]^=1;
    ui.dialog.items[8].active=briefcase_a;ui.dialog.focus=4;accept();oa=fake_lookup("/work/a.txt");assert(du_dialog_id(&ui)==246 && fake_nodes[oa].data[2]==fake_nodes[ba].data[2]);
    cancel();action(FILES_BRIEFCASE_STATUS);settle();assert(du_dialog_id(&ui)==246);cancel();
    /* Another status window splits a.txt while this sheet still shows a,b.
     * Its saved a row must never become b after the worker reloads metadata. */
    action(FILES_BRIEFCASE_STATUS);settle();assert(du_dialog_id(&ui)==246);
    struct fm_briefcase stale={0};
    assert(!fm_briefcase_open(&fake_vfs,"/Documents/Desktop/My Briefcase",0,&stale));
    unsigned split_a=stale.count;
    for(unsigned i=0;i<stale.count;i++)if(!strcmp(stale.records[i].member,"a.txt"))split_a=i;
    assert(split_a<stale.count);
    assert(!fm_briefcase_update(&fake_vfs,stale.root,&stale.records[split_a],FM_BC_SPLIT,NULL));
    fm_briefcase_free(&stale);
    int original_b=fake_lookup("/work/b.txt"),copy_b=fake_lookup("/Documents/Desktop/My Briefcase/b.txt");
    fake_nodes[original_b].data[0]=55;fake_nodes[copy_b].data[0]=99;
    ui.dialog.items[8].active=briefcase_a;ui.dialog.focus=3;accept();
    copy_b=fake_lookup("/Documents/Desktop/My Briefcase/b.txt");
    assert(fake_nodes[copy_b].data[0]==99);
    assert(app.job.state==FM_FAILED && app.job.error==EBUSY);cancel();
    /* Update a folder row through the real dialog and transfer worker. */
    fake_create("/work/briefcase-folder",FM_DIR);fake_create("/work/briefcase-folder/sub",FM_DIR);
    fake_file("/work/briefcase-folder/sub/child.txt",8,11);
    char *folder_source[]={"/work/briefcase-folder"};
    assert(!fm_briefcase_add(&fake_vfs,"/Documents/Desktop/My Briefcase",folder_source,1,NULL));
    fake_nodes[fake_lookup("/work/briefcase-folder/sub/child.txt")].data[0]=55;
    fake_file("/work/briefcase-folder/sub/new.txt",8,56);
    action(FILES_BRIEFCASE_STATUS);settle();assert(du_dialog_id(&ui)==246);
    unsigned folder_row=ui.dialog.items[8].count;
    for(unsigned i=0;i<ui.dialog.items[8].count;i++)if(!strcmp(ui.dialog.items[8].items[i].text[0],"briefcase-folder"))folder_row=i;
    assert(folder_row<ui.dialog.items[8].count);ui.dialog.items[8].active=folder_row;
    ui.dialog.focus=0;accept();assert(du_dialog_id(&ui)==246);
    assert(fake_nodes[fake_lookup("/Documents/Desktop/My Briefcase/briefcase-folder/sub/child.txt")].data[0]==55);
    assert(fake_lookup("/Documents/Desktop/My Briefcase/briefcase-folder/sub/new.txt")>=0);cancel();
    /* Changing the folder loads a fresh status sheet first; a stale selected
     * row must not apply a conflict choice to another Briefcase. */
    char *other_source[]={"/work/b.txt"};assert(!fm_briefcase_add(&fake_vfs,"/Documents/Second Briefcase",other_source,1,NULL));
    int other_original=fake_lookup("/work/b.txt"),other_copy=fake_lookup("/Documents/Second Briefcase/b.txt");
    fake_nodes[other_original].data[0]^=1;fake_nodes[other_copy].data[1]^=1;
    unsigned char other_saved=fake_nodes[other_copy].data[0];
    action(FILES_BRIEFCASE_STATUS);settle();du_set_text(&ui.dialog.items[9],"/Documents/Second Briefcase");ui.dialog.focus=3;accept();
    assert(du_dialog_id(&ui)==246 && !strcmp(ui.dialog.items[9].text,"/Documents/Second Briefcase"));
    assert(fake_nodes[other_copy].data[0]==other_saved && fake_nodes[other_original].data[0]!=fake_nodes[other_copy].data[0]);cancel();
    assert(!fm_registry_root_set(W32R_HKLM,"Software\\Clients\\Mail","","Ciuki Mail"));
    assert(!fm_registry_root_set(W32R_HKLM,"Software\\Clients\\Mail\\Ciuki Mail\\shell\\compose\\command","","\"/Programs/paint\" \"%1\""));
    select_name("a.txt");assert(fm_select_name(&app.model,"b.txt",1)>=0);launch_count=launches;
    action(FILES_SEND_TO);action(403);settle();assert(launches==launch_count+1 && !strcmp(launched,"/Programs/paint"));
    assert(strstr(argument,"/Documents/Mail Drafts/Message-") && strstr(argument,".eml"));
    int draft=fake_lookup(argument);assert(draft>=0);char *draft_text=calloc(1,(size_t)fake_nodes[draft].meta.size+1);assert(draft_text);
    memcpy(draft_text,fake_nodes[draft].data,(size_t)fake_nodes[draft].meta.size);
    assert(strstr(draft_text,"X-Unsent: 1") && strstr(draft_text,"filename*=UTF-8''a.txt") && strstr(draft_text,"filename*=UTF-8''b.txt"));free(draft_text);
    /* DLLPath-only Windows clients receive the full bounded selection file,
     * which the private PE consumes; they never receive a MIME draft. */
    assert(!fm_registry_root_set(W32R_HKCU,"Software\\Clients\\Mail","","Windows Mail"));
    assert(!fm_registry_root_set(W32R_HKLM,"Software\\Clients\\Mail\\Windows Mail","DLLPath","D:\\Mail\\mapi.dll"));
    select_name("a.txt");assert(fm_select_name(&app.model,"b.txt",1)>=0);launch_count=launches;
    action(FILES_SEND_TO);action(403);settle();assert(launches==launch_count+1 && !strcmp(launched,"/System/Win32/sendmail.exe"));
    char **mail_paths=NULL;unsigned mail_count=0;assert(!fm_shell_selection_read(&fake_vfs,argument,&mail_paths,&mail_count));
    assert(mail_count==2 && !strcmp(mail_paths[0],"/work/a.txt") && !strcmp(mail_paths[1],"/work/b.txt"));
    fm_drag_free(mail_paths,NULL,mail_count);assert(!fake_vfs.unlink(NULL,argument));
    assert(!fm_registry_root_set(W32R_HKCU,"Software\\Clients\\Mail","",""));
    /* Native and Win32 SendTo agree on the profile-root folder. Installed
     * providers replace built-ins and receive the whole selected list. */
    fake_create("/Windows",FM_DIR); fake_create("/Windows/Profiles",FM_DIR);
    fake_create("/Windows/Profiles/fm2",FM_DIR); fake_create("/Windows/Profiles/fm2/SendTo",FM_DIR);
    assert(!setenv("USERPROFILE","/Windows/Profiles/fm2",1));
    uint8_t encoded[DESK_LINK_BYTES];
    r=(struct desk_launch_record){.label="Mail Recipient",.target="/Programs/paint",.show=1};
    unsigned encoded_size=desk_link_encode(&r,encoded,sizeof(encoded)); assert(encoded_size);
    assert(!fm_write_new(&fake_vfs,"/Windows/Profiles/fm2/SendTo/Mail Recipient.lnk",encoded,encoded_size));
    r=(struct desk_launch_record){.label="Briefcase",.target="/Programs/ciuknote",.show=1};
    encoded_size=desk_link_encode(&r,encoded,sizeof(encoded)); assert(encoded_size);
    assert(!fm_write_new(&fake_vfs,"/Windows/Profiles/fm2/SendTo/Briefcase.lnk",encoded,encoded_size));
    select_name("a.txt"); assert(fm_select_name(&app.model,"b.txt",1)>=0);
    action(FILES_SEND_TO); assert(app.popup_count==6); launch_count=launches; action(403); settle();
    assert(launches==launch_count+1 && !strcmp(launched,"/Programs/paint"));
    assert(!strcmp(argument,"/work/a.txt") && !strcmp(argument2,"/work/b.txt"));
    action(FILES_SEND_TO); launch_count=launches; action(404); settle();
    assert(launches==launch_count+1 && !strcmp(launched,"/Programs/ciuknote") && !strcmp(argument2,"/work/b.txt"));
    assert(!unsetenv("USERPROFILE"));
    assert(!fm_registry_set(".ciuki\\ShellNew","NullFile","")); action(FILES_NEW_REGISTERED);
    char new_label[260]; assert(!fm_shellnew_label(".ciuki",new_label,sizeof(new_label)));
    /* fx-explorerperf round 5: the registry's defaults also offer Compressed (zipped) Folder (.zip ShellNew Data) */
    int new_action=0, zip_item=0;
    for (unsigned i=0;i<app.popup_count;i++) { if (!strcmp(app.popup[i].label,new_label)) new_action=app.popup[i].id; if (!strcmp(app.popup[i].label,"Compressed (zipped) Folder")) zip_item=1; }
    assert(app.popup_count==2 && new_action && zip_item); action(new_action); settle();
    char new_path[FM_PATH]; snprintf(new_path,sizeof(new_path),"/work/New %s.ciuki",new_label); assert(fake_lookup(new_path)>=0);
    assert(app.rename_index>=0 && !du_get(&ui,109)->hidden && !strcmp(app.model.entries[app.rename_index].name,fm_basename(new_path)));
    key(DU_KEY_ESC);
    char description[260]; memset(description,'x',250); strcpy(description+250,"é");
    assert(!fm_registry_set(".ciuki","","CiukiOS.explorer3") && !fm_registry_set("CiukiOS.explorer3","",description));
    action(25); settle();
    int created=fm_select_name(&app.model,fm_basename(new_path),0); assert(created>=0);
    assert(!strcmp(app.model.entries[created].registered_type,description) && !strcmp(files_row_type(&app,created),description));
    files_destroy(&app); du_release(&ui); wr_destroy(&registry); fm_registry_exchange=NULL; fake_assert_clean(); fake_reset();
    free(pixels); free(reference);
    printf("PASS G8 UI: Copy To/Move To folder browser and cancellation, Undo, SendTo/user folder, create/paste/new shortcuts, Bitmap, Open With once/always, File Types and ShellNew; %u frames equal full redraw\n",frames);
    fflush(stdout);
    return 0;
}
