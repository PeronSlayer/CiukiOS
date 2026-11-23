/* SPDX-License-Identifier: MIT
 * fx-deskitems: the owner's desktop of the trial machine (upd12o, 2026-11-23). His Desktop folder holds
 * "Worms Armageddon.lnk", "New Text Document.txt" and "hghghg.txt"; the shared (All Users) desktop holds the
 * bundled "Quake III Arena Demo" folder, whose installer files live in the protected store
 * /Programs/Installers/Quake III Arena Demo; Pictures and Network Neighborhood are shown too.
 *  1. New > Text Document (and Folder, Bitmap) opens the inline editor on the new item for every Arrange
 *     order, with and without Auto Arrange, also after a refresh in between; a rename keeps the focus on the
 *     renamed item. Before the fix the editor opened on "Quake III Arena Demo".
 *  2. Delete of the shared folder: a Standard user is asked whether to remove it from his desktop (never a
 *     silent refusal), an administrator deletes it to the Recycle Bin and is then offered the installer
 *     store; a kernel refusal reaches the user as a message or a Retry/Cancel dialog.
 * Included by desktop_folder_test.c (--deskitems FRAMES PORTRAIT). */
#define DI_USER "/CiukiOS/Users/CiukiUser/Desktop"
#define DI_(msgid) ciuki_dgettext("desktop",(msgid))   /* the desktop's catalog (the test has no text domain) */
#define DI_SHARED DESK_FOLDER   /* profile_common_folder(34) on a layout-0 host session */
#define DI_QUAKE "Quake III Arena Demo"
#define DI_STORE DESK_INSTALLER_STORE "/" DI_QUAKE
static int di_admin, di_deny_all, di_denied;
static const char *di_out;
static unsigned di_frames;
static int di_is_admin(void) { return di_admin; }
/* The kernel's rule for the fixture: the shared desktop and the store are administrator-write (POLICY_PROGRAM);
 * di_deny_all models the layout-0 anchor on /Documents/Desktop/Quake III Arena Demo, refused to everyone. */
static int di_protected(const char *path)
{
    size_t s=strlen(DI_SHARED "/"), p=strlen("/Programs/");
    return !strncasecmp(path,DI_SHARED "/",s) || !strncasecmp(path,"/Programs/",p);
}
static int di_refused(const char *path)
{
    if (!di_protected(path)) return 0;
    if (di_deny_all ? !strncasecmp(path,DI_SHARED "/" DI_QUAKE,strlen(DI_SHARED "/" DI_QUAKE)) : !di_admin) { di_denied++; return 1; }
    return 0;
}
static int di_rename(void *c,const char *a,const char *b) { if (di_refused(a) || di_refused(b)) return -EACCES; return fake_vfs.rename(c,a,b); }
static int di_unlink(void *c,const char *p) { if (di_refused(p)) return -EACCES; return fake_vfs.unlink(c,p); }
static int di_rmdir(void *c,const char *p) { if (di_refused(p)) return -EACCES; return fake_vfs.rmdir(c,p); }
static int di_mkdir(void *c,const char *p) { if (di_refused(p)) return -EACCES; return fake_vfs.mkdir(c,p); }
static int di_open(void *c,const char *p,int create) { if (create && di_refused(p)) return -EACCES; return fake_vfs.open(c,p,create); }
/* The message shows the English text or, in the Italian run, its translation. */
static int di_says(const char *en, const char *it)
{
    const char *language=getenv("DESKITEMS_LANGUAGE");
    return strstr(d.sh.message_text,language && !strcmp(language,"it") ? it : en)!=NULL;
}
static void dit_frame(const char *name)
{
    desk_composite(&d,(struct desk_box){0,0,(int)d.width,(int)d.height});
    if (di_out) {
        char path[1024]; snprintf(path,sizeof(path),"%s/%s.xrgb",di_out,name);
        FILE *f=fopen(path,"wb"); assert(f && fwrite(d.pixels,4,(size_t)d.width*d.height,f)==(size_t)d.width*d.height && !fclose(f));
    }
    di_frames++;
}
/* The job worker until it ends; a Retry/Cancel prompt (a refused item) is answered Cancel and counted. */
static unsigned di_prompts;
static void di_settle(void)
{
    for (unsigned k=0;k<6000;k++) {
        d.now_ns+=1000000; desk_folder_service(&d);
        struct desk_folder *f=d.sh.folder;
        if (f->busy && f->transfer && (f->transfer->ui_view.retry_error || f->prompt_window>=0)) {
            di_prompts++;
            if (f->prompt_window>=0) desk_folder_prompt_cancel(&d);
            else { desk_folder_dialog_key(&d,DU_KEY_ESC,1); desk_folder_dialog_key(&d,DU_KEY_ESC,0); }
        }
        if (!desk_folder_busy(&d) && !f->queued && !f->command && !f->action) return;
        struct timespec t={0,1000000}; nanosleep(&t,NULL);
    }
    assert(!"fx-deskitems: desktop worker timeout");
}
static void di_close_messages(void)
{
    for (int i=0;i<DESK_CLIENTS;i++) if (d.clients[i].window && d.clients[i].internal==DESK_INTERNAL_MESSAGE) desk_drop_client(&d,i);
    d.sh.confirm=0; d.sh.message_text[0]=0; d.sh.message_title[0]=0;
}
static void di_select(int k)
{
    assert(k>=3); d.focus=-1; d.sh.icon_selected=d.sh.anchor=k;
    for (int i=0;i<d.sh.icon_count;i++) d.sh.icons[i].selected=i==k;
}
static void di_refresh(void) { command(DF_REFRESH,-1); di_settle(); }
/* The name the inline editor is on, or NULL. */
static const char *di_editing(void)
{
    const struct desk_folder *f=d.sh.folder;
    return f->editing>=0 && (unsigned)f->editing<f->model.count ? f->model.entries[f->editing].name : NULL;
}
static void di_new_case(int kind, const char *made, int sort, int automatic)
{
    d.sh.cfg.icon_sort=sort; d.sh.cfg.icon_auto_arrange=automatic; d.sh.icon_count=0; desk_shell_apply(&d);
    command(kind,-1); di_settle();
    const char *on=di_editing();
    if (!on || strcmp(on,made)) { fprintf(stderr,"fx-deskitems: sort=%d auto=%d made '%s', editor on '%s'\n",sort,automatic,made,on ? on : "(none)"); abort(); }
    int k=named(made); assert(k>=3 && d.sh.icon_selected==k && d.sh.icons[k].selected);
    assert(d.sh.folder->editing==k-3);
    /* A refresh in between (an item made elsewhere, as by another program): the editor stays on the new item. */
    fake_file(DI_USER "/0 made elsewhere.txt",3,9);
    command(DF_REFRESH,-1); di_settle();
    on=di_editing(); assert(on && !strcmp(on,made));
    key(DU_KEY_ESC); assert(d.sh.folder->editing<0);
    char path[FM_PATH]; snprintf(path,sizeof(path),DI_USER "/%s",made);
    if (kind==DF_FOLDER) assert(!fake_vfs.rmdir(fake_vfs.ctx,path)); else assert(!fake_vfs.unlink(fake_vfs.ctx,path));
    assert(!fake_vfs.unlink(fake_vfs.ctx,DI_USER "/0 made elsewhere.txt"));
    di_refresh();
}
static void di_type(const char *s) { for (size_t i=0;s[i];i++) { d.sh.text_insert=(unsigned char)s[i]; (void)desk_shell_key(&d,0,1); d.sh.text_insert=0; } }
static void di_cached_hidden_shortcuts(void)
{
    const char *name="Shared Game.lnk";
    fake_file(DI_SHARED "/Shared Game.lnk",120,1); di_refresh();
    d.v3_links=calloc(3,sizeof(*d.v3_links)); assert(d.v3_links); d.v3_link_count=3;
    const char *roots[]={DI_SHARED,"/Windows/Desktop",DI_USER};
    for (unsigned i=0;i<3;i++) {
        struct desk_link_entry *link=&d.v3_links[i];
        snprintf(link->source,sizeof(link->source),"%s/%s",roots[i],name);
        snprintf(link->launch.label,sizeof(link->launch.label),"Cached game %u",i);
        strcpy(link->launch.target,"C:\\Games\\game.exe"); link->launch.show=1; link->desktop=1;
    }
    di_refresh(); assert(named(name)>=3 && named("Cached game 1")>=3 && named("Cached game 2")>=3);
    /* Remove the actual shared file through the Standard user's confirmation. */
    di_select(named(name)); key(DU_KEY_DELETE); desk_folder_service(&d);
    assert(d.sh.confirm==SH_CONFIRM_HIDE_SHARED); key(DU_KEY_ENTER); di_settle();
    assert(cfg_hidden_shared_has(&d.sh.cfg,"SHARED GAME.LNK"));
    assert(named(name)<0 && named("Cached game 0")<0 && named("Cached game 1")<0);
    assert(named("Cached game 2")>=3 && fake_lookup(DI_SHARED "/Shared Game.lnk")>=0);
    di_refresh(); poll_folder(&d);
    assert(named("Cached game 0")<0 && named("Cached game 1")<0 && named("Cached game 2")>=3);
    /* Restore visibility, including the legacy cached path absent from the folder model. */
    cfg_hidden_shared_clear(&d.sh.cfg); di_refresh();
    assert(named(name)>=3 && named("Cached game 0")<0 && named("Cached game 1")>=3);
    free(d.v3_links); d.v3_links=NULL; d.v3_link_count=0;
    assert(!fake_vfs.unlink(fake_vfs.ctx,DI_SHARED "/Shared Game.lnk")); di_refresh();
    puts("PASS fx-cxdesk hidden shared shortcuts: native and legacy caches stay hidden after refresh; personal cache survives; clearing restores visibility");
}
static void deskitems_cases(const char *frames, const char *portrait)
{
    setvbuf(stdout,NULL,_IOLBF,0); poll_frame=pthread_self(); out=NULL; di_out=frames; fake_reset(); fake_image_tree();
    (void)fake_create("/CiukiOS",FM_DIR); (void)fake_create("/CiukiOS/Users",FM_DIR); (void)fake_create("/CiukiOS/Users/CiukiUser",FM_DIR);
    assert(fake_create(DI_USER,FM_DIR)>=0); (void)fake_create(DESK_FOLDER,FM_DIR); fake_create(DESK_TRASH,FM_DIR);
    fake_file(DI_USER "/Worms Armageddon.lnk",120,1); fake_file(DI_USER "/New Text Document.txt",0,2); fake_file(DI_USER "/hghghg.txt",6,3);
    assert(fake_create(DI_SHARED "/" DI_QUAKE,FM_DIR)>=0);
    fake_file(DI_SHARED "/" DI_QUAKE "/Install Quake III Arena Demo.lnk",90,4);
    fake_file(DI_SHARED "/" DI_QUAKE "/Licence Agreement.lnk",90,5); fake_file(DI_SHARED "/" DI_QUAKE "/Read Me.lnk",90,6);
    (void)fake_create("/Programs",FM_DIR); assert(fake_create(DESK_INSTALLER_STORE,FM_DIR)>=0); assert(fake_create(DI_STORE,FM_DIR)>=0);
    fake_file(DI_STORE "/Q3ADemo.exe",4096,7); fake_file(DI_STORE "/Q3A_EULA.txt",300,8); fake_file(DI_STORE "/README.txt",200,9);
    desk_init(&d,&fake_ops,1024,768); d.launch=launch; d.icon=du_icon_argb;
    const char *names[]={"files","ciuknote","paint","viewer","quickview"};
    for (unsigned i=0;i<5;i++) { strcpy(d.programs[i].name,names[i]); snprintf(d.programs[i].path,sizeof(d.programs[i].path),"/Programs/%s",names[i]); }
    d.program_count=5;
    d.pixels=calloc(1024*768,4); assert(d.pixels);
    if (portrait) { d.portrait=malloc(256*256*4); assert(d.portrait); FILE *p=fopen(portrait,"rb"); assert(p && fread((void *)d.portrait,4,256*256,p)==256*256 && !fclose(p)); }
    static struct fm_vfs fs; fs=fake_vfs; fs.rename=di_rename; fs.unlink=di_unlink; fs.rmdir=di_rmdir; fs.mkdir=di_mkdir; fs.open=di_open;
    snprintf(d.sh.profile.desktop,sizeof(d.sh.profile.desktop),"%s",DI_USER);
    desk_folder_administrator=di_is_admin; di_admin=0;
    desk_shell_enable(&d); assert(!desk_folder_init(&d,&fs)); assert(d.sh.folder->merged);
    d.pictures_exists=1; d.sh.cfg.icon_auto_arrange=0; desk_folder_changed(&d);
    const char *const shown[]={"Worms Armageddon.lnk","New Text Document.txt","hghghg.txt",DI_QUAKE,DI_("Pictures"),DI_("Network Neighborhood")};
    for (unsigned i=0;i<6;i++) if (named(shown[i])<0) { fprintf(stderr,"missing %s\n",shown[i]); abort(); }
    dit_frame("deskitems-owner-desktop");
    di_cached_hidden_shortcuts();

    /* 1. The owner's steps: New > Text Document on his desktop opens the editor on "New Text Document (2).txt". */
    /* The owner's first step at 09:54 UTC: his desktop held "Worms Armageddon.lnk" and "hghghg.txt"; New >
     * Text Document made "New Text Document.txt" and the editor opened on "Quake III Arena Demo". */
    if (!getenv("DESKITEMS_LANGUAGE") || strcmp(getenv("DESKITEMS_LANGUAGE"),"it")) {
        assert(!fake_vfs.unlink(fake_vfs.ctx,DI_USER "/New Text Document.txt")); di_refresh();
        di_new_case(DF_TEXT,"New Text Document.txt",0,0);
        fake_file(DI_USER "/New Text Document.txt",0,2); di_refresh();
    }
    /* The names Windows gives a new item, in the session's language: "New Text Document (2).txt" here, as the
     * owner's desktop already holds "New Text Document.txt" (in Italian the first free name has no number). */
    char text_name[FM_NAME], folder_name[FM_NAME], bitmap_name[FM_NAME];
    { struct fm_model *m=&d.sh.folder->model; const struct fm_vfs saved=m->fs;
      assert(!fm_unique(m,DI_("New Text Document"),".txt",text_name) && !fm_unique(m,DI_("New Folder"),"",folder_name) &&
             !fm_unique(m,DI_("New Bitmap Image"),".bmp",bitmap_name)); m->fs=saved; }
    if (!getenv("DESKITEMS_LANGUAGE") || strcmp(getenv("DESKITEMS_LANGUAGE"),"it")) assert(!strcmp(text_name,"New Text Document (2).txt"));
    di_new_case(DF_TEXT,text_name,0,0);
    unsigned created=1;
    for (int sort=0;sort<4;sort++) for (int automatic=0;automatic<2;automatic++) {
        di_new_case(DF_TEXT,text_name,sort,automatic);
        di_new_case(DF_FOLDER,folder_name,sort,automatic);
        di_new_case(DF_BITMAP,bitmap_name,sort,automatic);
        created+=3;
    }
    d.sh.cfg.icon_sort=0; d.sh.cfg.icon_auto_arrange=0; d.sh.icon_count=0; desk_shell_apply(&d);
    /* Through the real menu input: right-click the desktop, New, Text Document; the frame shows the editor. */
    d.mouse_x=600; d.mouse_y=400; assert(desk_shell_button(&d,CIUKI_BUTTON_RIGHT,1)); desk_shell_button(&d,CIUKI_BUTTON_RIGHT,0);
    { int row=-1; for (int i=0;i<d.sh.menus[0].count;i++) if (d.sh.menus[0].items[i].action==SH_ACT_SUBMENU && d.sh.menus[0].items[i].arg==SH_MENU_NEW) row=i;
      assert(row>=0); d.sh.menus[0].hot=row; key(DU_KEY_ENTER); assert(d.sh.levels==2 && d.sh.menus[1].kind==SH_MENU_NEW);
      int text=-1; for (int i=0;i<d.sh.menus[1].count;i++) if (d.sh.menus[1].items[i].action==SH_ACT_FILE && d.sh.menus[1].items[i].arg==DF_TEXT) text=i;
      assert(text>=0); d.sh.menus[1].hot=text; key(DU_KEY_ENTER); }
    di_settle();
    assert(di_editing() && !strcmp(di_editing(),text_name));
    dit_frame("deskitems-new-text-editor");
    /* Typing a name and Enter renames that file; the focus stays on the renamed item (named, not a row). */
    di_type("Lista spesa"); key(DU_KEY_ENTER); di_settle();
    assert(fake_lookup(DI_USER "/Lista spesa.txt")>=0 && fake_lookup(DI_SHARED "/" DI_QUAKE)>=0);
    { int k=named("Lista spesa.txt"); assert(k>=3 && d.sh.icon_selected==k); }
    dit_frame("deskitems-renamed");
    assert(!fake_vfs.unlink(fake_vfs.ctx,DI_USER "/Lista spesa.txt")); di_refresh();
    printf("PASS fx-deskitems new items: %u creations over 4 orders x free/auto arrangement, editor on the new item, kept across a refresh\n",created+1);

    /* 2a. Standard user: Delete on the shared folder asks to remove it from this desktop; No keeps it. */
    di_admin=0; di_denied=0;
    di_select(named(DI_QUAKE)); key(DU_KEY_DELETE); desk_folder_service(&d);
    assert(d.sh.confirm==SH_CONFIRM_HIDE_SHARED && di_says("shared by all users","condiviso da tutti gli utenti") && strstr(d.sh.message_text,DI_QUAKE));
    dit_frame("deskitems-standard-question");
    key(DU_KEY_ESC); assert(!d.sh.confirm); di_settle();
    assert(named(DI_QUAKE)>=3 && fake_lookup(DI_SHARED "/" DI_QUAKE)>=0 && !di_denied);
    /* Yes: the entry leaves his desktop, the files stay for the other users, polls and refreshes keep it hidden. */
    di_select(named(DI_QUAKE)); key(DU_KEY_DELETE); desk_folder_service(&d);
    assert(d.sh.confirm==SH_CONFIRM_HIDE_SHARED); key(DU_KEY_ENTER); di_settle();
    assert(named(DI_QUAKE)<0 && fake_lookup(DI_SHARED "/" DI_QUAKE)>=0 && fake_lookup(DI_STORE "/Q3ADemo.exe")>=0);
    assert(cfg_hidden_shared_has(&d.sh.cfg,DI_QUAKE) && d.sh.want_save && !di_denied && !d.sh.confirm);
    di_refresh(); assert(named(DI_QUAKE)<0);
    poll_folder(&d); assert(named(DI_QUAKE)<0);
    { static char text[CFG_TEXT_MAX]; static struct ciuki_settings again; size_t n=cfg_format(&d.sh.cfg,text,sizeof(text)); assert(n);
      cfg_defaults(&again); assert(!cfg_parse(&again,text,n) && cfg_hidden_shared_has(&again,"quake iii arena demo")); }
    dit_frame("deskitems-standard-removed");
    /* A selection of the shared folder and his own file: the shared one is removed from his desktop, then his
     * own file gets the usual Recycle Bin question. */
    cfg_hidden_shared_clear(&d.sh.cfg); di_refresh(); assert(named(DI_QUAKE)>=3);
    { int q=named(DI_QUAKE), h=named("hghghg.txt"); di_select(q); d.sh.icons[h].selected=1; }
    key(DU_KEY_DELETE); desk_folder_service(&d);
    assert(d.sh.confirm==SH_CONFIRM_HIDE_SHARED && strstr(d.sh.message_text,DI_QUAKE) && di_says("shared by all users","condiviso da tutti gli utenti"));
    key(DU_KEY_ENTER); di_settle();
    assert(d.sh.confirm==SH_CONFIRM_DELETE && strstr(d.sh.message_text,"hghghg.txt"));
    dit_frame("deskitems-standard-own-question");
    key(DU_KEY_ENTER); di_settle();
    assert(named(DI_QUAKE)<0 && named("hghghg.txt")<0 && in_bin("hghghg.txt") && fake_lookup(DI_SHARED "/" DI_QUAKE)>=0 && !di_denied);
    printf("PASS fx-deskitems standard user: shared folder removed from his desktop only (asked, No keeps it), own items to the Recycle Bin\n");

    /* 2b. Layout-0 anchor (refused to every subject): the administrator's delete is refused with a message or a
     * Retry/Cancel prompt, never silently, and no installer question follows. */
    cfg_hidden_shared_clear(&d.sh.cfg); di_refresh(); assert(named(DI_QUAKE)>=3);
    di_admin=1; di_deny_all=1; di_denied=0; di_prompts=0; di_close_messages();
    di_select(named(DI_QUAKE)); key(DU_KEY_DELETE); desk_folder_service(&d);
    assert(d.sh.confirm==SH_CONFIRM_DELETE && !strcmp(d.sh.message_title,DI_("Confirm Folder Delete")));
    key(DU_KEY_ENTER); di_settle();
    assert(di_denied && fake_lookup(DI_SHARED "/" DI_QUAKE)>=0);
    assert(di_prompts || d.sh.message_text[0]);
    assert(d.sh.confirm!=SH_CONFIRM_INSTALLER && !d.sh.folder->installer[0]);
    printf("PASS fx-deskitems refusal: kernel refusal shown (%s), no installer question\n",di_prompts ? "Retry/Cancel prompt" : "message");
    di_close_messages(); di_deny_all=0; di_refresh();

    /* 2c. Administrator: the folder goes to the Recycle Bin, then the installer store is offered; No keeps it. */
    di_denied=0;
    di_select(named(DI_QUAKE)); key(DU_KEY_DELETE); desk_folder_service(&d);
    assert(d.sh.confirm==SH_CONFIRM_DELETE && di_says("Recycle Bin","Cestino"));
    dit_frame("deskitems-admin-question");
    key(DU_KEY_ENTER); di_settle();
    assert(fake_lookup(DI_SHARED "/" DI_QUAKE)<0 && in_bin(DI_QUAKE) && named(DI_QUAKE)<0);
    assert(d.sh.confirm==SH_CONFIRM_INSTALLER && strstr(d.sh.message_text,"C:\\Programs\\Installers\\" DI_QUAKE));
    dit_frame("deskitems-admin-installer-question");
    key(DU_KEY_ESC); di_settle(); assert(fake_lookup(DI_STORE "/Q3ADemo.exe")>=0 && !d.sh.confirm);
    /* Again with Yes (the folder restored as the image has it): the store goes to the Recycle Bin too. */
    assert(fake_create(DI_SHARED "/" DI_QUAKE,FM_DIR)>=0); fake_file(DI_SHARED "/" DI_QUAKE "/Read Me.lnk",90,6); di_refresh();
    di_select(named(DI_QUAKE)); key(DU_KEY_DELETE); desk_folder_service(&d); key(DU_KEY_ENTER); di_settle();
    assert(d.sh.confirm==SH_CONFIRM_INSTALLER); key(DU_KEY_ENTER); di_settle();
    assert(fake_lookup(DI_STORE)<0 && fake_lookup(DI_STORE "/Q3ADemo.exe")<0 && in_bin(DI_QUAKE)>=2 && !di_denied);
    printf("PASS fx-deskitems administrator: shared folder to the Recycle Bin, installer store offered (No keeps it, Yes recycles it)\n");
    desk_folder_administrator=NULL;
    printf("PASS fx-deskitems: %u frames\n",di_frames);
}
