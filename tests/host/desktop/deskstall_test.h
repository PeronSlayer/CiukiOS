/* SPDX-License-Identifier: MIT
 * Real input/service/composite/present turns while an injected VFS sleeps.
 * Every VFS entry asserts that it runs off the UI thread, including errors. */
static pthread_mutex_t stall_lock=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t stall_changed=PTHREAD_COND_INITIALIZER;
static _Atomic int stall_guard;
static int stall_block,stall_entered,stall_released,stall_skip;
static unsigned stall_wakes,stall_frames;
static void stall_wake(void *ctx) { (void)ctx; __atomic_add_fetch(&stall_wakes,1,__ATOMIC_RELAXED); }
static void stall_vfs(void)
{
    if (!stall_guard) return;
    assert(!pthread_equal(pthread_self(),poll_frame));
    pthread_mutex_lock(&stall_lock);
    if (stall_block && stall_skip) --stall_skip;
    else if (stall_block) {
        stall_entered=1; pthread_cond_signal(&stall_changed);
        while (!stall_released) pthread_cond_wait(&stall_changed,&stall_lock);
        stall_block=0;
    }
    pthread_mutex_unlock(&stall_lock);
}
/* fx-deskbasics: CiukiOS's readdir (CIUKI_DIRENT_METADATA, apps/files/vfs.c
 * list) carries type, size and time but no device; stat carries st_dev
 * (drive+1). stall_nodev lists as the native table does. */
static int stall_nodev;
struct stall_nodev_emit { fm_emit emit; void *arg; };
static int stall_nodev_entry(const char *name,const struct fm_meta *meta,void *arg)
{ const struct stall_nodev_emit *n=arg; struct fm_meta m=*meta; m.dev=0; return n->emit(name,&m,n->arg); }
static int stall_list(void *c,const char *p,unsigned f,fm_emit emit,void *arg)
{
    stall_vfs();
    if (stall_nodev) { struct stall_nodev_emit n={emit,arg}; return fake_vfs.list(c,p,f,stall_nodev_entry,&n); }
    return fake_vfs.list(c,p,f,emit,arg);
}
static int stall_stat(void *c,const char *p,struct fm_meta *m)
{ stall_vfs(); return fake_vfs.stat_path(c,p,m); }
static int stall_open(void *c,const char *p,int w)
{ stall_vfs(); return fake_vfs.open(c,p,w); }
static int stall_read(void *c,int fd,void *p,unsigned n)
{ stall_vfs(); return fake_vfs.read(c,fd,p,n); }
static int stall_write(void *c,int fd,const void *p,unsigned n)
{ stall_vfs(); return fake_vfs.write(c,fd,p,n); }
static int stall_close(void *c,int fd) { stall_vfs(); return fake_vfs.close(c,fd); }
static int stall_sync(void *c,int fd) { stall_vfs(); return fake_vfs.sync(c,fd); }
static int stall_mkdir(void *c,const char *p) { stall_vfs(); return fake_vfs.mkdir(c,p); }
static int stall_unlink(void *c,const char *p) { stall_vfs(); return fake_vfs.unlink(c,p); }
static int stall_rmdir(void *c,const char *p) { stall_vfs(); return fake_vfs.rmdir(c,p); }
static int stall_rename(void *c,const char *p,const char *q) { stall_vfs(); return fake_vfs.rename(c,p,q); }
static int stall_present(int display,int surface,const struct ciuki_rect *r)
{ (void)display; (void)surface; assert(r->width && r->height); ++stall_frames; return 0; }
static void stall_arm(void)
{
    pthread_mutex_lock(&stall_lock); stall_block=1; stall_entered=stall_released=0; pthread_mutex_unlock(&stall_lock);
}
static void stall_wait_entered(void)
{
    pthread_mutex_lock(&stall_lock);
    while (!stall_entered) pthread_cond_wait(&stall_changed,&stall_lock);
    pthread_mutex_unlock(&stall_lock);
}
static void stall_release(void)
{
    pthread_mutex_lock(&stall_lock); stall_released=1; pthread_cond_broadcast(&stall_changed); pthread_mutex_unlock(&stall_lock);
}
static void stall_wait_wake(unsigned before)
{
    for (unsigned k=0;__atomic_load_n(&stall_wakes,__ATOMIC_RELAXED)==before;k++) {
        assert(k<5000); struct timespec pause={0,1000000}; nanosleep(&pause,NULL);
    }
}
static void stall_settle(void)
{
    for (unsigned k=0;k<5000;k++) {
        d.now_ns=folder_clock(CLOCK_MONOTONIC); desk_folder_service(&d);
        if (!desk_folder_busy(&d)) return;
        struct timespec pause={0,1000000}; nanosleep(&pause,NULL);
    }
    assert(!"storage action did not complete");
}
static void stall_turns(const char *name)
{
    stall_wait_entered();
    uint64_t begin=folder_clock(CLOCK_MONOTONIC),max=0; unsigned turns=0,frames=stall_frames;
    do {
        uint64_t at=folder_clock(CLOCK_MONOTONIC); d.now_ns=at;
        unsigned before=stall_frames;
        struct ciuki_input_event ev={.type=CIUKI_INPUT_MOTION,.value=(turns&1) ? 1 : -1,.value2=0,.monotonic_ns=at};
        desk_input(&d,&ev); desk_folder_service(&d);
        assert(!desk_redraw(&d));
        assert(stall_frames>before);
        uint64_t ns=folder_clock(CLOCK_MONOTONIC)-at; if (ns>max) max=ns;
        ++turns; struct timespec pause={0,2000000}; nanosleep(&pause,NULL);
    } while (folder_clock(CLOCK_MONOTONIC)-begin<2100000000ull);
    assert(desk_folder_busy(&d) && turns>100 && stall_frames>frames);
    assert(max<20000000ull);
    printf("PASS fx-deskstall %s: blocked_ms=2100 turns=%u presents=%u input_to_present_max_us=%llu bound_us=20000\n",
        name,turns,stall_frames-frames,(unsigned long long)(max/1000));
    stall_release(); stall_settle();
}
static const char *stall_profile;
static void stall_init(unsigned width,unsigned height)
{
    poll_frame=pthread_self(); fake_reset(); fake_image_tree();
    fake_create(DESK_FOLDER,FM_DIR); fake_create(DESK_TRASH,FM_DIR);
    fake_file(DESK_FOLDER "/source.txt",7,1);
    struct desk_ops ops=fake_ops; ops.present=stall_present;
    desk_init(&d,&ops,width,height); d.launch=launch; d.icon=du_icon_argb;
    d.pixels=calloc(width*height,4); assert(d.pixels);
    static struct fm_vfs fs; fs=fake_vfs;
    fs.list=stall_list; fs.stat_path=stall_stat; fs.open=stall_open; fs.read=stall_read;
    fs.write=stall_write; fs.close=stall_close; fs.sync=stall_sync; fs.mkdir=stall_mkdir;
    fs.rename=stall_rename; fs.unlink=stall_unlink; fs.rmdir=stall_rmdir;
    if (stall_profile) snprintf(d.sh.profile.desktop,sizeof(d.sh.profile.desktop),"%s",stall_profile);
    desk_shell_enable(&d); assert(!desk_folder_init(&d,&fs));
    d.wake=stall_wake; d.wake_ctx=NULL; stall_guard=1;
}
static void stall_destroy(void)
{
    stall_guard=0; d.wake=NULL; desk_folder_destroy(&d);
    for (int i=0;i<DESK_CLIENTS;i++) if (d.clients[i].channel>=0) desk_drop_client(&d,i);
    desk_render_release(&d); free(d.pixels);
    sh_icons_free(&d); free(d.sh.autoplay.workspace); d.sh.autoplay.workspace=NULL;   /* fx-redsd: icon strings, AutoPlay workspace */
}
/* fx-deskbasics: the owner's report, "I cannot rename a .txt file on the
 * desktop, it gives an error". Every captured desktop item carried the
 * listing's metadata, whose device is unknown (0) on CiukiOS, while the
 * worker's stat returns st_dev: item_validate refused the item as stale
 * (ESTALE, also FA_DRAG_SAVE command=-6 error=-116 in the hardware logs).
 * Rename (Enter, F2 and a click outside the edit), delete to the bin,
 * copy/cut/paste, drag to Files, create shortcut and properties run on a
 * personal and on an All Users item with a native-like listing. */
static void native_listing_case(void)
{
    const char *user="/Documents/PersonalDesktop";
    stall_nodev=1; stall_profile=user; stall_init(1024,768); stall_profile=NULL; stall_guard=0;
    fake_file("/Documents/PersonalDesktop/nota.txt",5,2);
    struct desk_folder *f=d.sh.folder;
    command(DF_REFRESH,-1); stall_settle();
    /* F2 + typing + Enter on the user's own .txt. */
    int i=named("nota.txt"); assert(i>=3); d.sh.icon_selected=i; d.sh.icons[i].selected=1;
    key(DU_KEY_F2); assert(f->editing==i-3 && f->select_all);
    strcpy(f->edit,"lettera.txt"); f->cursor=(unsigned)strlen(f->edit); f->select_all=0;
    key(DU_KEY_ENTER); stall_settle();
    if (d.sh.message_text[0]) printf("rename message: %s\n",d.sh.message_text);
    assert(!d.sh.message_text[0]);
    assert(fake_lookup("/Documents/PersonalDesktop/lettera.txt")>=0 && fake_lookup("/Documents/PersonalDesktop/nota.txt")<0);
    /* The context menu's Rename on the All Users item, committed by a click outside. */
    i=named("source.txt"); assert(i>=3);
    desk_folder_rename(&d,i); assert(f->editing==i-3);
    strcpy(f->edit,"origine.txt"); f->select_all=0;
    desk_folder_command(&d,DF_RENAME,f->editing,0,0); stall_settle();
    assert(!d.sh.message_text[0]);
    assert(fake_lookup(DESK_FOLDER "/origine.txt")>=0 && fake_lookup(DESK_FOLDER "/source.txt")<0);
    /* Copy, then paste into the desktop (a copy of the item). */
    i=named("lettera.txt"); assert(i>=3);
    desk_folder_command(&d,DF_COPY,i-3,0,0); stall_settle(); assert(!d.sh.message_text[0]);
    desk_folder_command(&d,DF_PASTE,-1,0,0); stall_settle(); assert(!d.sh.message_text[0]);
    assert(fake_lookup("/Documents/PersonalDesktop/Copy of lettera.txt")>=0 || fake_lookup("/Documents/PersonalDesktop/lettera (2).txt")>=0 ||
           fake_lookup("/Documents/PersonalDesktop/Copia di lettera.txt")>=0);
    /* Drag to Files: the drag object is saved (FA_DRAG_SAVE). */
    char *paths[]={"/Documents/PersonalDesktop/lettera.txt"};
    assert(!desk_folder_transfer(&d,paths,1,"/Documents",FM_EFFECT_COPY,0,0,0,0)); stall_settle();
    assert(!d.sh.message_text[0] && fake_lookup("/Documents/lettera.txt")>=0);
    /* Properties and permanent delete of the own item. */
    i=named("lettera.txt"); assert(i>=3);
    desk_folder_command(&d,DF_PROPERTIES,i-3,0,0); stall_settle(); assert(strstr(d.sh.message_text,"lettera.txt"));
    d.sh.message_text[0]=0; close_message();
    desk_folder_command(&d,DF_DELETE,i-3,0,RB_PERMANENT); desk_folder_service(&d); stall_settle();
    if (d.sh.confirm) confirm();
    stall_settle();
    assert(fake_lookup("/Documents/PersonalDesktop/lettera.txt")<0);
    stall_destroy(); stall_nodev=0;
    printf("PASS fx-deskbasics native listing: rename own/All Users item, copy/paste, drag to Files, properties, delete with device-less listings\n");
}
/* fx-deskbasics: Windows 98 Explorer's inline rename on the desktop, in the
 * session's language (LC_MESSAGES): the slow double click (a second single
 * click on the selected icon's label renames after the double-click time; a
 * double click opens; a click on the picture does not rename), an unchanged
 * name, an empty name, the extension question (No keeps, Yes renames) and a
 * refused rename named in words, never as an errno number. */
static void label_click(int k,uint64_t at)
{
    d.mouse_x=d.sh.icons[k].box.x+d.sh.icons[k].box.w/2; d.mouse_y=d.sh.icons[k].box.y+60;
    d.now_ns=at; desk_shell_button(&d,CIUKI_BUTTON_LEFT,1); desk_shell_button(&d,CIUKI_BUTTON_LEFT,0);
}
static void rename_ux_case(void)
{
    const char *lang=getenv("LC_MESSAGES"); int it=lang && !strncmp(lang,"it",2);
    const char *user="/Documents/PersonalDesktop";
    stall_nodev=1; stall_profile=user; stall_init(1024,768); stall_profile=NULL; stall_guard=0;
    fake_file("/Documents/PersonalDesktop/nota.txt",5,2); fake_file("/Documents/PersonalDesktop/altro.txt",5,3);
    struct desk_folder *f=d.sh.folder;
    command(DF_REFRESH,-1); stall_settle();
    int i=named("nota.txt"); assert(i>=3);
    uint64_t t=folder_clock(CLOCK_MONOTONIC), dbl=(uint64_t)d.sh.cfg.double_click_ms*1000000ull;
    /* First click selects; a second one after the double-click time arms the rename. */
    label_click(i,t); assert(d.sh.icon_selected==i && f->editing<0 && !d.sh.rename_click_ns);
    t+=2*dbl; label_click(i,t); assert(d.sh.rename_click_ns && f->editing<0);
    d.now_ns=t+dbl/2; desk_shell_tick(&d); assert(f->editing<0);              /* still a possible double click */
    d.now_ns=t+dbl+1; desk_shell_tick(&d); assert(f->editing==i-3 && f->select_all && !d.sh.rename_click_ns);
    /* An unchanged name closes the edit without a storage command. */
    key(DU_KEY_ENTER); assert(f->editing<0 && !f->queued && !desk_folder_busy(&d));
    /* An explicit F2 edit wins over an already armed label-click timer. */
    t+=4*dbl; label_click(i,t); assert(d.sh.rename_click_ns);
    key(DU_KEY_F2); key(0x2d); /* x replaces the selected name; fx-renameedit: the extension is not selected */
    assert(!strcmp(f->edit,"x.txt") && !d.sh.rename_click_ns);
    d.now_ns=t+2*dbl; desk_shell_tick(&d);
    assert(!strcmp(f->edit,"x.txt") && !f->select_all);
    key(DU_KEY_ESC);
    /* A double click on the selected label opens the item and never renames. */
    t+=4*dbl; label_click(i,t); launched[0]=0; label_click(i,t+dbl/4);
    d.now_ns=t+3*dbl; desk_shell_tick(&d); assert(f->editing<0 && !d.sh.rename_click_ns);
    close_message();
    /* A second click on the picture (not the label) does not rename. */
    t+=4*dbl; d.mouse_x=d.sh.icons[i].box.x+d.sh.icons[i].box.w/2; d.mouse_y=d.sh.icons[i].box.y+20; d.now_ns=t;
    desk_shell_button(&d,CIUKI_BUTTON_LEFT,1); desk_shell_button(&d,CIUKI_BUTTON_LEFT,0);
    d.now_ns=t+2*dbl; desk_shell_tick(&d); assert(f->editing<0);
    /* An empty name asks for one; the edit stays open. */
    desk_folder_rename(&d,i); strcpy(f->edit,"   "); f->select_all=0; key(DU_KEY_ENTER);
    assert(f->editing==i-3 && !f->queued && strstr(d.sh.message_text,it ? "È necessario digitare un nome di file." : "You must type a filename."));
    close_message();
    /* A changed extension asks first; closing the question (No) keeps the name. */
    strcpy(f->edit,"nota.doc"); key(DU_KEY_ENTER);
    assert(d.sh.confirm==SH_CONFIRM_EXTENSION && f->extension_pending && !f->queued && !desk_folder_busy(&d));
    assert(strstr(d.sh.message_text,it ? "potrebbe non essere più utilizzabile" : "the file may become unusable"));
    close_message(); assert(!d.sh.confirm && f->editing<0 && !f->extension_pending);
    assert(fake_lookup("/Documents/PersonalDesktop/nota.txt")>=0 && fake_lookup("/Documents/PersonalDesktop/nota.doc")<0);
    /* Yes renames with the new extension. */
    i=named("nota.txt"); desk_folder_rename(&d,i); strcpy(f->edit,"nota.doc"); f->select_all=0; key(DU_KEY_ENTER);
    assert(d.sh.confirm==SH_CONFIRM_EXTENSION); confirm(); d.sh.message_text[0]=0; stall_settle();
    assert(fake_lookup("/Documents/PersonalDesktop/nota.doc")>=0 && fake_lookup("/Documents/PersonalDesktop/nota.txt")<0 && !d.sh.message_text[0]);
    /* A refused rename names the item and the reason in words. */
    i=named("nota.doc"); assert(i>=3); desk_folder_rename(&d,i); strcpy(f->edit,"altro.txt"); f->select_all=0;
    key(DU_KEY_ENTER); confirm(); d.sh.message_text[0]=0; stall_settle();
    printf("rename refusal: %s / %s\n",d.sh.message_title,d.sh.message_text);
    assert(!strcmp(d.sh.message_title,it ? "Errore durante la ridenominazione del file" : "Error Renaming File"));
    assert(strstr(d.sh.message_text,it ? "Impossibile rinominare nota.doc:" : "Cannot rename nota.doc:"));
    assert(strstr(d.sh.message_text,it ? "Esiste già" : "already exists") && !strstr(d.sh.message_text,"(17)") && !strstr(d.sh.message_text,"(-17)"));
    assert(f->editing==i-3);   /* Explorer leaves the edit open on the typed name */
    close_message(); key(DU_KEY_ESC); assert(f->editing<0);
    /* Refused, trimmed input leaves a usable caret, including after spaces
     * were removed at both ends. Continue through real shell key handling. */
    i=named("nota.doc"); desk_folder_rename(&d,i);
    strcpy(f->edit,"  bad:name.doc  "); f->cursor=(unsigned)strlen(f->edit); f->select_all=0;
    key(DU_KEY_ENTER); stall_settle();
    assert(f->editing==i-3 && !strcmp(f->edit,"bad:name.doc") && f->cursor==strlen(f->edit));
    close_message(); key(DU_KEY_BACKSPACE); key(0x2d);
    assert(!strcmp(f->edit,"bad:name.dox") && f->cursor==strlen(f->edit)); key(DU_KEY_ESC);
    /* F2 on My Documents renames its label only (no storage command). */
    d.sh.icon_selected=1; for (int k=0;k<d.sh.icon_count;k++) d.sh.icons[k].selected=k==1;
    key(DU_KEY_F2); assert(d.sh.icon_editing==1); key(DU_KEY_ESC);
    stall_destroy(); stall_nodev=0;
    printf("PASS fx-deskbasics rename UX (%s): slow click, double click, picture click, unchanged, empty, extension No/Yes, refusal in words, system icon F2\n",it ? "it" : "en");
}
/* fx-explorer: Folder Options' Web style (Files sends DESK_SETTINGS_FOLDER_CLICK)
 * on the desktop icons: an unmodified click opens at the release, Ctrl/Shift
 * clicks only select, a drag never opens, pointing selects after the hover
 * time, no slow-click rename; the double-click style returns afterwards. */
static char web_opened[FM_PATH];
static int web_open(struct desktop *desktop, const char *path) { (void)desktop; snprintf(web_opened,sizeof(web_opened),"%s",path); return 0; }
static void web_click_case(void)
{
    const char *user="/Documents/PersonalDesktop";
    stall_nodev=1; stall_profile=user; stall_init(1024,768); stall_profile=NULL; stall_guard=0;
    fake_file("/Documents/PersonalDesktop/nota.txt",5,2); fake_file("/Documents/PersonalDesktop/altro.txt",5,3);
    command(DF_REFRESH,-1); stall_settle();
    int i=named("nota.txt"), j=named("altro.txt"); assert(i>=3 && j>=3);
    assert(desk_shell_folder_click(&d,2)==-EINVAL);
    d.sh.want_save=0; assert(!desk_shell_folder_click(&d,1) && d.sh.cfg.folder_single_click && d.sh.want_save);
    char text[CFG_TEXT_MAX]; assert(cfg_format(&d.sh.cfg,text,sizeof(text)) && strstr(text,"folder_single_click=1\n"));
    struct ciuki_settings parsed; cfg_defaults(&parsed); assert(!cfg_parse(&parsed,text,strlen(text)) && parsed.folder_single_click);
    uint64_t t=folder_clock(CLOCK_MONOTONIC), dbl=(uint64_t)d.sh.cfg.double_click_ms*1000000ull;
    web_opened[0]=0; d.open_path=web_open; label_click(i,t); stall_settle();
    assert(strstr(web_opened,"nota.txt") && !d.sh.rename_click_ns);   /* one click opened it */
    /* Ctrl+click selects without opening. */
    web_opened[0]=0; d.sh.modifiers=DU_CTRL; label_click(j,t+4*dbl); d.sh.modifiers=0;
    assert(!web_opened[0] && desk_shell_icon_marked(&d,j));
    /* A drag from an icon never opens it. */
    d.mouse_x=d.sh.icons[i].box.x+d.sh.icons[i].box.w/2; d.mouse_y=d.sh.icons[i].box.y+20; d.now_ns=t+8*dbl;
    desk_shell_button(&d,CIUKI_BUTTON_LEFT,1); d.mouse_x+=40; d.mouse_y+=40; desk_shell_motion(&d);
    d.mouse_x-=40; d.mouse_y-=40; desk_shell_button(&d,CIUKI_BUTTON_LEFT,0); stall_settle();
    if (d.sh.dnd.active || d.sh.dnd.loading) { desk_shell_key(&d,DU_KEY_ESC,1); desk_shell_key(&d,DU_KEY_ESC,0); stall_settle(); }
    assert(!web_opened[0]);
    /* Pointing selects after the hover time, without opening. */
    for (int k=0;k<d.sh.icon_count;k++) d.sh.icons[k].selected=0;
    d.sh.icon_selected=-1; d.mouse_x=d.sh.icons[j].box.x+d.sh.icons[j].box.w/2; d.mouse_y=d.sh.icons[j].box.y+20;
    d.now_ns=t+20*dbl; desk_shell_motion(&d); desk_shell_tick(&d); assert(!desk_shell_icon_marked(&d,j));
    d.now_ns+=DESK_WEB_POINT_NS/2; desk_shell_tick(&d); assert(!desk_shell_icon_marked(&d,j));
    d.now_ns+=DESK_WEB_POINT_NS; desk_shell_tick(&d); assert(desk_shell_icon_marked(&d,j) && d.sh.icon_selected==j && !web_opened[0]);
    /* Double-click style again: one click only selects. */
    assert(!desk_shell_folder_click(&d,0) && !d.sh.cfg.folder_single_click);
    t+=40*dbl; label_click(i,t); stall_settle(); assert(!web_opened[0] && desk_shell_icon_marked(&d,i));
    d.open_path=NULL; stall_destroy(); stall_nodev=0;
    printf("PASS fx-explorer desktop click style: single click opens, Ctrl selects, drag never opens, point-to-select, settings line, double click restored\n");
}
static void accepted_command_case(const char *kind)
{
    if (!strcmp(kind,"native-listing")) { native_listing_case(); return; }
    if (!strcmp(kind,"rename-ux")) { rename_ux_case(); return; }
    if (!strcmp(kind,"web-click")) { web_click_case(); return; }
    const char *user="/Documents/PersonalDesktop";
    stall_profile=user; stall_init(1024,768); stall_profile=NULL;
    int source=named("source.txt"); assert(source>=3);
    struct desk_folder *f=d.sh.folder;
    if (strstr(kind,"-volume")) {
        if (!strcmp(kind,"rename-volume")) {
            strcpy(f->edit,"Refused.txt"); stall_arm(); desk_folder_command(&d,DF_RENAME,source-3,0,0); desk_folder_service(&d);
        } else if (!strcmp(kind,"delete-volume")) {
            stall_arm(); desk_folder_command(&d,DF_DELETE,source-3,0,RB_PERMANENT); desk_folder_service(&d);
        } else {
            char *paths[]={DESK_FOLDER "/source.txt"}; stall_arm();
            assert(!desk_folder_transfer(&d,paths,1,"/Documents",!strcmp(kind,"move-volume") ? FM_EFFECT_MOVE : FM_EFFECT_COPY,0,0,0,0));
        }
        stall_wait_entered(); fake_nodes[fake_lookup(DESK_FOLDER "/source.txt")].meta.dev++;
        stall_release(); stall_settle();
        assert(fake_lookup(DESK_FOLDER "/source.txt")>=0 && fake_lookup(DESK_FOLDER "/Refused.txt")<0 && fake_lookup("/Documents/source.txt")<0);
        assert(!d.sh.confirm && !f->pending_count);
    } else if (!strcmp(kind,"browse-edit") || !strcmp(kind,"next-edit")) {
        desk_folder_shortcut_begin(&d); strcpy(f->shortcut_target,DESK_FOLDER "/source.txt");
        stall_arm(); desk_folder_shortcut_action(&d,!strcmp(kind,"browse-edit") ? 1 : 3); stall_wait_entered();
        desk_folder_shortcut_key(&d,0,'X');
        stall_release(); stall_settle();
        assert(f->wizard==1 && !strcmp(f->shortcut_target,DESK_FOLDER "/source.txtX"));
    } else if (!strcmp(kind,"rename")) {
        strcpy(f->edit,"Accepted.txt");
        stall_skip=1; stall_arm(); desk_folder_command(&d,DF_RENAME,source-3,0,0); desk_folder_service(&d); stall_wait_entered();
        fake_file("/Documents/PersonalDesktop/source.txt",3,4);
        struct fm_model changed; fm_init(&changed,&f->model.fs); strcpy(changed.path,user);
        stall_guard=0; assert(!fm_refresh(&changed)); fm_destroy(&changed); stall_guard=1;
        stall_release(); stall_settle();
        assert(fake_lookup(DESK_FOLDER "/Accepted.txt")>=0);
        assert(fake_lookup("/Documents/PersonalDesktop/source.txt")>=0);
        assert(fake_lookup("/Documents/PersonalDesktop/Accepted.txt")<0);
    } else if (!strcmp(kind,"delete") || !strcmp(kind,"copy") || !strcmp(kind,"move")) {
        /* Remove the accepted personal item during I/O: a merged VFS must
         * never fall back to the same-named shared item. */
        fake_file("/Documents/PersonalDesktop/source.txt",3,4);
        stall_guard=0; assert(!fm_refresh(&f->model)); desk_folder_changed(&d); stall_guard=1;
        source=named("source.txt");
        if (!strcmp(kind,"delete")) {
            desk_folder_command(&d,DF_DELETE,source-3,0,RB_PERMANENT); desk_folder_service(&d); stall_settle();
            assert(d.sh.confirm); stall_arm(); confirm(); stall_wait_entered();
        } else {
            char *paths[]={"/Documents/PersonalDesktop/source.txt"};
            stall_arm(); assert(!desk_folder_transfer(&d,paths,1,"/Documents",!strcmp(kind,"move") ? FM_EFFECT_MOVE : FM_EFFECT_COPY,0,0,0,0)); stall_wait_entered();
        }
        assert(!fake_vfs.unlink(fake_vfs.ctx,"/Documents/PersonalDesktop/source.txt"));
        stall_release(); stall_settle();
        assert(fake_lookup(DESK_FOLDER "/source.txt")>=0);
        assert(fake_lookup("/Documents/source.txt")<0);
    } else if (!strcmp(kind,"new")) {
        stall_arm(); command(DF_REFRESH,-1); stall_wait_entered();
        desk_folder_command(&d,DF_TEXT,-1,0,0);
        strcpy(f->model.path,"/Documents");
        stall_release(); stall_settle();
        assert(fake_lookup("/Documents/PersonalDesktop/New Text Document.txt")>=0);
        assert(fake_lookup("/Documents/New Text Document.txt")<0);
        f->editing=-1;
    } else if (!strcmp(kind,"properties")) {
        stall_arm(); command(DF_REFRESH,-1); stall_wait_entered();
        desk_folder_command(&d,DF_PROPERTIES,source-3,0,0);
        fake_nodes[fake_lookup(DESK_FOLDER "/source.txt")].meta.size=999;
        stall_release(); stall_settle();
        assert(strstr(d.sh.message_text,"Size: 7 bytes"));
    } else if (!strcmp(kind,"wizard")) {
        desk_folder_shortcut_begin(&d); f->wizard=2;
        strcpy(f->shortcut_target,DESK_FOLDER "/source.txt"); strcpy(f->shortcut_args,"accepted args"); strcpy(f->shortcut_name,"Accepted");
        stall_arm(); command(DF_REFRESH,-1); stall_wait_entered();
        desk_folder_shortcut_action(&d,3);
        strcat(f->shortcut_name,"X"); strcpy(f->shortcut_target,"/Programs/files"); strcpy(f->shortcut_args,"later args");
        stall_release(); stall_settle();
        int n=fake_lookup("/Documents/PersonalDesktop/Accepted.lnk"); assert(n>=0);
        struct desk_launch_record record;
        assert(desk_link_decode(fake_nodes[n].data,(unsigned)fake_nodes[n].meta.size,&record));
        assert(!strcmp(record.target,DESK_FOLDER "/source.txt") && !strcmp(record.arguments,"accepted args"));
    } else {
        desk_folder_shortcut_begin(&d);
        f->picker=calloc(1,sizeof(*f->picker)); assert(f->picker);
        fm_init(f->picker,&fake_vfs); assert(!fm_navigate(f->picker,DESK_FOLDER)); f->wizard=3; f->wizard_focus=1;
        fm_select_name(f->picker,"source.txt",0);
        stall_arm(); desk_folder_shortcut_action(&d,2); stall_wait_entered();
        desk_folder_shortcut_action(&d,3); assert(f->wizard==1);
        stall_release(); stall_settle();
        assert(f->wizard==1 && !strcmp(f->shortcut_target,DESK_FOLDER "/source.txt"));
    }
    printf("PASS accepted %s: immutable physical identity and accepted values survive deferred execution\n",kind);
    stall_destroy();
}
/* Review-0403: every secondary producer uses the same accepted identity.
 * Mutate the union's latest map without publishing its rows to the desktop. */
static void capture_change_map(void)
{
    struct fm_model changed; fm_init(&changed,&d.sh.folder->model.fs);
    strcpy(changed.path,d.sh.folder->model.path);
    stall_guard=0; assert(!fm_refresh(&changed)); fm_destroy(&changed); stall_guard=1;
}
static void capture_menu_choose(const char *label)
{
    int row=-1;
    for (int i=0;i<d.sh.menus[0].count;i++) if (!strcmp(d.sh.menus[0].items[i].label,label)) row=i;
    assert(row>=0); d.sh.menus[0].hot=row; key(DU_KEY_ENTER);
}
static int captured_link_read(struct desktop *desktop,const char *path,struct desk_launch_record *out)
{
    assert(desktop->v3_link_count==1 && !strcmp(path,desktop->v3_links[0].source));
    *out=desktop->v3_links[0].launch; return 0;
}
static void captured_producer_case(const char *kind)
{
    stall_profile="/Documents/PersonalDesktop"; stall_init(1024,768); stall_profile=NULL;
    struct desk_folder *f=d.sh.folder;
    fake_file(DESK_FOLDER "/z.txt",4,2); fake_create(DESK_FOLDER "/Target",FM_DIR);
    stall_guard=0; assert(!fm_refresh(&f->model)); desk_folder_changed(&d); stall_guard=1;
    int source=named("source.txt"),z=named("z.txt"),target=named("Target");
    assert(source>=3 && z>=3 && target>=3);
    d.focus=-1; d.sh.icon_selected=source; d.sh.icons[source].selected=1;
    if (!strncmp(kind,"handoff-",8)) {
        strcpy(d.programs[0].name,"files"); strcpy(d.programs[0].path,"/Programs/files"); d.program_count=1; launched[0]=0;
        int single=strstr(kind,"single")!=NULL, stale=strstr(kind,"stale")!=NULL;
        if (!single) d.sh.icons[z].selected=1;
        d.sh.menu_owner=source; desk_menu_open(&d,SH_MENU_ICON,500,200);
        fake_file("/Documents/PersonalDesktop/source.txt",3,3); capture_change_map();
        const char *label=strstr(kind,"move") ? "Move To Folder..." : strstr(kind,"send") ? "Send To..." : "Copy To Folder...";
        if (stale) stall_arm();
        capture_menu_choose(label);
        if (stale) {
            stall_wait_entered(); fake_nodes[fake_lookup(DESK_FOLDER "/source.txt")].meta.dev++;
            stall_release();
        }
        stall_settle();
        if (stale) assert(!launched[0]);
        else {
            const char *manifest=strchr(launched,'@'); assert(manifest);
            char **paths=NULL; unsigned count=0;
            assert(!fm_shell_selection_read(&fake_vfs,manifest+1,&paths,&count));
            assert(count==(single ? 1u : 2u) && !strcmp(paths[0],DESK_FOLDER "/source.txt"));
            if (!single) assert(!strcmp(paths[1],DESK_FOLDER "/z.txt"));
            fm_drag_free(paths,NULL,count);
        }
    } else if (!strncmp(kind,"legacy-",7)) {
        fake_create("/Documents/PersonalDesktop/Target",FM_DIR); capture_change_map();
        d.mouse_x=d.sh.icons[target].box.x+48; d.mouse_y=d.sh.icons[target].box.y+30;
        stall_arm(); desk_folder_drop(&d,-1,strstr(kind,"move") ? 0 : 1); stall_wait_entered();
        if (strstr(kind,"stale")) fake_nodes[fake_lookup(DESK_FOLDER "/Target")].meta.dev++;
        stall_release(); stall_settle();
        assert(fake_lookup("/Documents/PersonalDesktop/Target/source.txt")<0);
        assert((fake_lookup(DESK_FOLDER "/Target/source.txt")>=0)==(strstr(kind,"stale")==NULL));
    } else if (!strcmp(kind,"paste-promise")) {
        /* fx-explorerperf round 3: another window's Copy out of a compressed folder is still being extracted (the
         * clipboard holds its promise): the desktop's Paste waits for those files, in its job's Preparing phase, instead
         * of pasting the previous clipboard; they are pasted when the copy publishes them. */
        struct fm_model *other=calloc(1,sizeof(*other)); assert(other); fm_init(other,&fake_vfs);
        other->clipboard=calloc(1,sizeof(char *)); other->clipboard[0]=strdup(DESK_FOLDER "/z.txt"); other->clipboard_count=1;
        assert(!fm_clipboard_save(other)); assert(!fm_clipboard_promise(other,99));
        d.sh.menu_owner=target; desk_menu_open(&d,SH_MENU_ICON,500,200); capture_menu_choose("Paste");
        for (unsigned k=0;k<15;k++) { struct timespec pause={0,20000000}; nanosleep(&pause,NULL); d.now_ns=folder_clock(CLOCK_MONOTONIC); desk_folder_service(&d); }
        assert(desk_folder_busy(&d) && fake_lookup(DESK_FOLDER "/Target/z.txt")<0);   /* waiting; the previous clipboard is not pasted */
        stall_arm(); stall_wait_entered();   /* the job's next look at the clipboard holds while the files are published */
        fake_create("/tmp/Temporary Directory 1 for a.zip",FM_DIR); fake_file("/tmp/Temporary Directory 1 for a.zip/zipped.txt",5,1);
        fm_clipboard_clear(other); other->clipboard=calloc(1,sizeof(char *)); other->clipboard[0]=strdup("/tmp/Temporary Directory 1 for a.zip/zipped.txt"); other->clipboard_count=1;
        assert(!fm_clipboard_publish(other));
        stall_release(); stall_settle();
        assert(fake_lookup(DESK_FOLDER "/Target/zipped.txt")>=0 && fake_lookup(DESK_FOLDER "/Target/z.txt")<0);
        fm_destroy(other); free(other);
        puts("PASS fx-explorerperf round 3 the desktop's Paste waits for a promised copy and pastes its files");
    } else if (!strncmp(kind,"paste-",6)) {
        command(DF_COPY,source-3); stall_settle();
        stall_arm(); command(DF_REFRESH,-1); stall_wait_entered();
        d.sh.menu_owner=target; desk_menu_open(&d,SH_MENU_ICON,500,200); capture_menu_choose("Paste");
        /* Refresh completes before Paste Into dispatch, replacing the UI's
         * accepted metadata, or removing the row entirely. */
        if (strstr(kind,"missing")) {
            assert(!fake_vfs.rmdir(fake_vfs.ctx,DESK_FOLDER "/Target"));
            unsigned before=__atomic_load_n(&stall_wakes,__ATOMIC_RELAXED);
            stall_release(); stall_wait_wake(before);
            fake_create(DESK_FOLDER "/Target",FM_DIR);
            fake_nodes[fake_lookup(DESK_FOLDER "/Target")].meta.dev++;
        } else {
            fake_nodes[fake_lookup(DESK_FOLDER "/Target")].meta.dev++;
            stall_release();
        }
        stall_settle();
        assert(fake_lookup(DESK_FOLDER "/Target/source.txt")<0);
    } else if (!strncmp(kind,"drag-",5)) {
        int x=d.sh.icons[source].box.x+48,y=d.sh.icons[source].box.y+30;
        d.mouse_x=x; d.mouse_y=y; d.buttons=1; d.now_ns+=1000000000ull;
        desk_shell_button(&d,1,1); dnd_move(x+12,y+12); stall_settle();
        assert(d.sh.dnd.active && d.sh.dnd.count==1);
        assert(d.sh.dnd.items && d.sh.dnd.items[0].known);
        fake_file("/Documents/PersonalDesktop/source.txt",3,3); capture_change_map();
        d.sh.modifiers=strstr(kind,"link") ? DU_CTRL|DU_SHIFT : DU_CTRL;
        dnd_move(d.sh.icons[target].box.x+48,d.sh.icons[target].box.y+30);
        assert(d.sh.dnd.kind==SH_DROP_ICON);
        if (strstr(kind,"source")) {
            int node=fake_lookup(DESK_FOLDER "/source.txt"); fake_nodes[node].meta.dev++;
            f->model.entries[source-3].meta=fake_nodes[node].meta;
        } else {
            int node=fake_lookup(DESK_FOLDER "/Target"); fake_nodes[node].meta.dev++;
            f->model.entries[target-3].meta=fake_nodes[node].meta;
        }
        d.buttons=0; desk_shell_button(&d,1,0); d.sh.modifiers=0; stall_settle();
        assert(fake_lookup(DESK_FOLDER "/Target/source.txt")<0);
        int links=0; for (unsigned i=0;i<FAKE_NODES;i++) if (fake_nodes[i].live && strstr(fake_nodes[i].path,"/Target/") && strstr(fake_nodes[i].path,".lnk")) links++;
        assert(!links);
    } else if (!strncmp(kind,"shortcut-drop-",14)) {
        /* The target is outside both displayed Desktop roots and custom menus. */
        const char *outside="/Documents/Outside";
        fake_create(outside,FM_DIR); fake_nodes[fake_lookup(outside)].meta.dev=17;
        struct desk_launch_record record={.show=1};
        strcpy(record.label,"Outside"); strcpy(record.target,outside);
        fm_link_identity(&fake_vfs,&record);
        char link[FM_PATH]; stall_guard=0;
        assert(!fm_shortcut(&f->model,&record,link)); assert(!fm_refresh(&f->model)); desk_folder_changed(&d); stall_guard=1;
        int icon=named(fm_basename(link)); assert(icon>=3);
        d.v3_links=calloc(1,sizeof(*d.v3_links)); assert(d.v3_links);
        d.v3_link_count=1; d.v3_links[0].launch=record; strcpy(d.v3_links[0].source,link);
        d.v3_link_read=captured_link_read;
        d.sh.media.generation[2]=41; desk_folder_media_update(&d);
        source=named("source.txt"); assert(source>=3);
        d.sh.icon_selected=source; d.sh.icons[source].selected=1;
        int x=d.sh.icons[source].box.x+48,y=d.sh.icons[source].box.y+30;
        d.mouse_x=x; d.mouse_y=y; d.buttons=1; d.now_ns+=1000000000ull;
        desk_shell_button(&d,1,1); dnd_move(x+12,y+12); stall_settle();
        assert(d.sh.dnd.active && d.sh.dnd.count==1);
        d.sh.modifiers=DU_CTRL;
        x=d.sh.icons[icon].box.x+48; y=d.sh.icons[icon].box.y+30; dnd_move(x,y);
        assert(d.sh.dnd.kind==SH_DROP_ICON && !strcmp(d.sh.dnd.destination,outside));
        assert(d.sh.dnd.destination_item.known && d.sh.dnd.destination_item.meta.dev==17);
        if (strstr(kind,"device")) fake_nodes[fake_lookup(outside)].meta.dev++;
        else if (strstr(kind,"type")) fake_nodes[fake_lookup(outside)].meta.type=FM_OTHER;
        else if (strstr(kind,"generation")) { d.sh.media.generation[2]=42; desk_folder_media_update(&d); }
        /* A cached-resolution hover must keep its first captured generation. */
        dnd_move(x+1,y+1);
        assert(d.sh.dnd.destination_item.generation==41);
        d.buttons=0; desk_shell_button(&d,1,0); d.sh.modifiers=0; stall_settle();
        assert((fake_lookup("/Documents/Outside/source.txt")>=0)==(strstr(kind,"-ok")!=NULL));
    } else if (!strncmp(kind,"browse-nav-",11)) {
        const char *outside="/Documents/Outside";
        fake_create(outside,FM_DIR); fake_nodes[fake_lookup(outside)].meta.dev=17;
        fake_file("/Documents/Outside/inside.txt",2,1);
        desk_folder_shortcut_begin(&d); f->picker=calloc(1,sizeof(*f->picker)); assert(f->picker);
        fm_init(f->picker,&fake_vfs); assert(!fm_navigate(f->picker,"/Documents"));
        assert(fm_select_name(f->picker,"Outside",0)>=0); f->wizard=3; f->wizard_focus=1;
        d.sh.media.generation[2]=41; desk_folder_media_update(&d);
        stall_arm(); desk_folder_shortcut_key(&d,DU_KEY_ENTER,0); stall_wait_entered();
        if (strstr(kind,"device")) fake_nodes[fake_lookup(outside)].meta.dev++;
        else if (strstr(kind,"type")) fake_nodes[fake_lookup(outside)].meta.type=FM_OTHER;
        else if (strstr(kind,"generation")) { d.sh.media.generation[2]=42; desk_folder_media_update(&d); }
        stall_release(); stall_settle();
        if (strstr(kind,"-ok")) assert(!strcmp(f->picker->path,outside) && !f->wizard_error[0]);
        else assert(!strcmp(f->picker->path,"/Documents") && f->wizard_error[0]);
    } else if (!strcmp(kind,"link-result")) {
        /* Inspect this operation's published view before a later idle poll
         * can hide a broken publication by repairing it. */
        f->poll_ns=folder_clock(CLOCK_MONOTONIC);
        char *paths[]={DESK_FOLDER "/source.txt"};
        assert(!desk_folder_transfer(&d,paths,1,"/Documents/PersonalDesktop",FM_EFFECT_LINK,0,0,0,0)); stall_settle();
        assert(named("source.txt")>=3 && named("Target")>=3);
        int link=named("Shortcut to source.txt.lnk"); assert(link>=3);
        assert(!strcmp(d.sh.icons[link].argument,"/Documents/PersonalDesktop/Shortcut to source.txt.lnk"));
    } else if (!strcmp(kind,"wizard-target")) {
        desk_folder_shortcut_begin(&d); f->picker=calloc(1,sizeof(*f->picker)); assert(f->picker);
        fm_init(f->picker,&fake_vfs); assert(!fm_navigate(f->picker,DESK_FOLDER)); f->wizard=3; f->wizard_focus=1;
        assert(fm_select_name(f->picker,"source.txt",0)>=0); desk_folder_shortcut_action(&d,3);
        assert(f->wizard==1 && f->shortcut_item.known);
        desk_folder_shortcut_action(&d,3); stall_settle(); assert(f->wizard==2);
        strcpy(f->shortcut_name,"Refused");
        fake_nodes[fake_lookup(DESK_FOLDER "/source.txt")].meta.dev++;
        desk_folder_shortcut_action(&d,3); stall_settle();
        assert(fake_lookup("/Documents/PersonalDesktop/Refused.lnk")<0);
    } else if (!strncmp(kind,"generation-",11)) {
        d.sh.media.generation[2]=41; desk_folder_media_update(&d);
        if (strstr(kind,"undo")) { strcpy(f->edit,"Kept.txt"); command(DF_RENAME,source-3); stall_settle(); }
        stall_arm(); command(DF_REFRESH,-1); stall_wait_entered();
        if (strstr(kind,"new")) desk_folder_command(&d,DF_TEXT,-1,0,0);
        else if (strstr(kind,"undo")) desk_folder_command(&d,DF_UNDO,-1,0,0);
        else if (strstr(kind,"finish")) {
            desk_folder_shortcut_begin(&d); f->wizard=2;
            strcpy(f->shortcut_target,DESK_FOLDER "/source.txt"); strcpy(f->shortcut_name,"Rejected"); desk_folder_shortcut_action(&d,3);
        } else desk_folder_command(&d,DF_COPY,source-3,0,0);
        d.sh.media.generation[2]=42; desk_folder_media_update(&d);
        stall_release(); stall_settle();
        assert(!f->model.clipboard_count);
        if (strstr(kind,"undo")) assert(fake_lookup(DESK_FOLDER "/Kept.txt")>=0 && fake_lookup(DESK_FOLDER "/source.txt")<0);
        assert(fake_lookup("/Documents/PersonalDesktop/New Text Document.txt")<0);
        assert(fake_lookup("/Documents/PersonalDesktop/Rejected.lnk")<0);
    } else assert(!"unknown captured producer");
    printf("PASS captured producer %s: accepted physical path, device metadata and generation retained\n",kind);
    free(d.v3_links); d.v3_links=NULL; d.v3_link_count=0;
    stall_destroy();
}
static void deferred_command_cases(void)
{
    stall_init(1024,768);
    stall_arm(); command(DF_REFRESH,-1); stall_wait_entered();
    /* Refresh will insert an item ahead of the one the user still sees. */
    fake_file(DESK_FOLDER "/a.txt",1,1);
    int source=named("source.txt"); assert(source>=3);
    d.sh.icon_selected=source; d.sh.icons[source].selected=1; d.focus=-1;
    key(DU_KEY_DELETE);
    stall_release(); stall_settle();
    assert(d.sh.folder->pending_count==1);
    assert(!strcmp(d.sh.folder->pending[0],DESK_FOLDER "/source.txt"));
    assert(d.sh.confirm); confirm(); stall_settle();
    assert(fake_lookup(DESK_FOLDER "/a.txt")>=0);
    assert(fake_lookup(DESK_FOLDER "/source.txt")<0);
    puts("PASS deferred command identity: Refresh insertion cannot retarget Delete");
    stall_destroy();

    /* Exercise both keyboard and context-menu producers. The user can change
     * the selection/text again while an older Refresh owns its snapshot. */
    const int commands[]={DF_COPY,DF_CUT,DF_RENAME,DF_SHORTCUT,DF_DELETE};
    for (unsigned k=0;k<sizeof(commands)/sizeof(*commands);k++) {
        stall_init(1024,768);
        fake_file(DESK_FOLDER "/z.txt",2,2);
        stall_guard=0; assert(!fm_refresh(&d.sh.folder->model)); desk_folder_changed(&d); stall_guard=1;
        stall_arm(); command(DF_REFRESH,-1); stall_wait_entered();
        fake_file(DESK_FOLDER "/a.txt",1,1);
        source=named("source.txt"); int z=named("z.txt"); assert(source>=3 && z>=3);
        d.focus=-1; d.sh.icon_selected=source; d.sh.icons[source].selected=1;
        if (commands[k]==DF_RENAME) {
            key(DU_KEY_F2); strcpy(d.sh.folder->edit,"renamed.txt"); key(DU_KEY_ENTER);
            strcpy(d.sh.folder->edit,"later-input.txt");
        } else if (commands[k]==DF_SHORTCUT) g19_context(source,"Create Shortcut");
        else {
            d.sh.icons[z].selected=1; /* immutable multi-selection */
            if (commands[k]==DF_DELETE) { d.sh.modifiers=DU_SHIFT; key(DU_KEY_DELETE); }
            else { d.sh.modifiers=DU_CTRL; key(commands[k]==DF_COPY ? 0x2e : 0x2d); }
            d.sh.modifiers=0;
        }
        d.sh.icons[source].selected=d.sh.icons[z].selected=0;
        d.sh.icon_selected=0; d.sh.focus_unselected=1;
        stall_release(); stall_settle();
        struct desk_folder *f=d.sh.folder;
        if (commands[k]==DF_COPY || commands[k]==DF_CUT) {
            assert(f->model.clipboard_count==2 && f->model.cut==(commands[k]==DF_CUT));
            assert(!strcmp(f->model.clipboard[0],DESK_FOLDER "/source.txt"));
            assert(!strcmp(f->model.clipboard[1],DESK_FOLDER "/z.txt"));
        } else if (commands[k]==DF_RENAME) {
            assert(fake_lookup(DESK_FOLDER "/renamed.txt")>=0 && fake_lookup(DESK_FOLDER "/later-input.txt")<0);
            assert(fake_lookup(DESK_FOLDER "/source.txt")<0);
        } else if (commands[k]==DF_SHORTCUT) {
            assert(f->model.count==4); int links=0;
            for (unsigned i=0;i<f->model.count;i++) if (strstr(f->model.entries[i].name,".lnk")) {
                char path[FM_PATH]; struct desk_launch_record record;
                assert(!fm_entry_path(&f->model,i,path) && !fm_link_read(&fake_vfs,path,&record));
                assert(!strcmp(record.target,DESK_FOLDER "/source.txt")); ++links;
            }
            assert(links==1);
        } else {
            assert(f->pending_count==2 && (f->delete_flags&RB_PERMANENT));
            assert(!strcmp(f->pending[0],DESK_FOLDER "/source.txt") && !strcmp(f->pending[1],DESK_FOLDER "/z.txt"));
            confirm(); stall_settle();
            assert(fake_lookup(DESK_FOLDER "/source.txt")<0 && fake_lookup(DESK_FOLDER "/z.txt")<0);
        }
        assert(fake_lookup(DESK_FOLDER "/a.txt")>=0);
        printf("PASS deferred command %d: captured target, selection, flags and edit survive Refresh\n",commands[k]);
        stall_destroy();
    }
    for (unsigned replace=0;replace<2;replace++) {
        stall_init(1024,768);
        stall_arm(); command(DF_REFRESH,-1); stall_wait_entered();
        source=named("source.txt"); d.focus=-1; d.sh.icon_selected=source;
        key(DU_KEY_DELETE);
        assert(!fake_vfs.unlink(fake_vfs.ctx,DESK_FOLDER "/source.txt"));
        if (replace) fake_create(DESK_FOLDER "/source.txt",FM_DIR);
        fake_file(DESK_FOLDER "/a.txt",1,1);
        stall_release(); stall_settle();
        assert(!d.sh.confirm && !d.sh.folder->pending_count);
        assert(fake_lookup(DESK_FOLDER "/a.txt")>=0);
        if (replace) assert(fake_lookup(DESK_FOLDER "/source.txt")>=0);
        puts("PASS deferred command revalidation: missing or changed-type target is refused");
        stall_destroy();
    }
    for (unsigned edit=0;edit<2;edit++) {
        stall_init(1024,768);
        stall_arm(); command(DF_REFRESH,-1); stall_wait_entered();
        fake_file(DESK_FOLDER "/a.txt",1,1);
        source=named("source.txt"); d.focus=-1; d.sh.icon_selected=source;
        if (edit) { key(DU_KEY_F2); strcpy(d.sh.folder->edit,"renamed.txt"); }
        else { d.sh.menu_owner=source; desk_menu_open(&d,SH_MENU_ICON,500,200); }
        unsigned before=__atomic_load_n(&stall_wakes,__ATOMIC_RELAXED);
        stall_release(); stall_wait_wake(before); desk_folder_service(&d);
        assert(named("a.txt")<0 && named("source.txt")==source && d.sh.folder->action);
        if (edit) key(DU_KEY_ENTER);
        else {
            int row=-1;
            for (int i=0;i<d.sh.menus[0].count;i++) if (!strcmp(d.sh.menus[0].items[i].label,"Copy")) row=i;
            assert(row>=0); d.sh.menus[0].hot=row; key(DU_KEY_ENTER);
        }
        stall_settle();
        if (edit) assert(fake_lookup(DESK_FOLDER "/renamed.txt")>=0);
        else assert(d.sh.folder->model.clipboard_count==1 && !strcmp(d.sh.folder->model.clipboard[0],DESK_FOLDER "/source.txt"));
        puts("PASS deferred snapshot: open context menu/inline edit pins displayed identities");
        stall_destroy();
    }
    stall_init(1024,768);
    source=named("source.txt"); command(DF_COPY,source-3); stall_settle();
    fake_create(DESK_FOLDER "/Target",FM_DIR);
    stall_guard=0; assert(!fm_refresh(&d.sh.folder->model)); desk_folder_changed(&d); stall_guard=1;
    stall_arm(); command(DF_REFRESH,-1); stall_wait_entered();
    fake_create(DESK_FOLDER "/AAA",FM_DIR);
    source=named("Target"); d.focus=-1; d.sh.icon_selected=source;
    g19_context(source,"Paste"); stall_release(); stall_settle();
    assert(fake_lookup(DESK_FOLDER "/Target/source.txt")>=0);
    assert(fake_lookup(DESK_FOLDER "/AAA/source.txt")<0);
    puts("PASS deferred Paste Into: inserted folder cannot replace captured destination");
    stall_destroy();
    stall_init(1024,768);
    fake_create(DESK_FOLDER "/Target",FM_DIR);
    stall_guard=0; assert(!fm_refresh(&d.sh.folder->model)); desk_folder_changed(&d); stall_guard=1;
    int target=named("Target"); source=named("source.txt");
    assert(target>=3 && source>=3);
    d.sh.icon_selected=source;
    d.mouse_x=d.sh.icons[target].box.x+48; d.mouse_y=d.sh.icons[target].box.y+30;
    stall_arm(); desk_folder_drop(&d,-1,1); stall_wait_entered();
    /* A new selection used to change the completion-time destination test. */
    d.sh.icon_selected=target; d.mouse_x=900; d.mouse_y=600;
    stall_release(); stall_settle();
    assert(fake_lookup(DESK_FOLDER "/Target/source.txt")>=0);
    puts("PASS deferred legacy drop: captured destination survives selection/pointer changes");
    stall_destroy();
}
static void deferred_drag_cases(void)
{
    stall_init(1024,768);
    d.sh.cfg.icon_auto_arrange=0;
    int source=named("source.txt"); assert(source>=3);
    struct desk_box before=d.sh.icons[source].box;
    int x=before.x+48,y=before.y+30;
    d.now_ns+=1000000000ull; d.mouse_x=x; d.mouse_y=y; d.buttons=1;
    desk_shell_button(&d,CIUKI_BUTTON_LEFT,1);
    stall_arm(); dnd_move(x+10,y+10); stall_wait_entered();
    /* fx-deskicons: the drag is live while the manifest is still being written. */
    assert(d.sh.dnd.active && d.sh.dnd.saving==1 && !d.sh.dnd.loading);
    int selected=dnd_count();
    d.sh.modifiers=DU_CTRL; key(0x1e); d.sh.modifiers=0;
    assert(dnd_count()==selected); /* the drag owns its selection */
    dnd_move(x+200,y+200);
    stall_release(); stall_settle();
    assert(d.sh.dnd.active && !d.sh.dnd.saving && d.sh.dnd.start_x==x && d.sh.dnd.start_y==y);
    d.buttons=0; desk_shell_button(&d,CIUKI_BUTTON_LEFT,0);
    source=named("source.txt");
    int gx,gy; dnd_cell(before.x+200,before.y+200,&gx,&gy);
    assert(!d.sh.dnd.active && d.sh.icons[source].box.x==gx && d.sh.icons[source].box.y==gy);
    puts("PASS deferred drag origin: full press-to-release displacement survives blocked manifest I/O");
    stall_destroy();
    /* fx-deskicons: a release while the worker is still held drops the icon (the old code discarded the
     * drag: every drop made before the disk answered was lost); Esc cancels and the late completion is ignored. */
    for (unsigned cancel=0;cancel<2;cancel++) {
        stall_init(1024,768); source=named("source.txt"); before=d.sh.icons[source].box;
        x=before.x+48; y=before.y+30;
        d.now_ns+=1000000000ull; d.mouse_x=x; d.mouse_y=y; d.buttons=1;
        desk_shell_button(&d,CIUKI_BUTTON_LEFT,1);
        stall_arm(); dnd_move(x+10,y+10); stall_wait_entered();
        dnd_move(x+300,y+200);
        if (cancel) key(DU_KEY_ESC);
        else { d.buttons=0; desk_shell_button(&d,CIUKI_BUTTON_LEFT,0); }
        assert(!d.sh.dnd.active && !d.sh.dnd.loading);
        source=named("source.txt"); dnd_cell(before.x+300,before.y+200,&gx,&gy);
        if (cancel) assert(d.sh.icons[source].box.x==before.x && d.sh.icons[source].box.y==before.y);
        else assert(d.sh.icons[source].box.x==gx && d.sh.icons[source].box.y==gy);
        stall_release(); stall_settle();
        assert(!d.sh.dnd.active && !d.sh.dnd.loading && !d.sh.dnd.saving);
        source=named("source.txt");
        if (cancel) assert(d.sh.icons[source].box.x==before.x && d.sh.icons[source].box.y==before.y);
        else assert(d.sh.icons[source].box.x==gx && d.sh.icons[source].box.y==gy);
        stall_destroy();
    }
    puts("PASS fx-deskicons deferred drag: a release before the manifest is written drops on the grid, Esc cancels, late completion ignored");
    for (unsigned reused=0;reused<2;reused++) {
        stall_init(1024,768);
        char *paths[]={DESK_FOLDER "/source.txt"}; char types[]={'F'};
        assert(!fm_drag_save(&fake_vfs,paths,types,1));
        fake_channel(55); int client=desk_add_client(&d,55); assert(client>=0);
        d.clients[client].window=1; d.clients[client].minimized=2;
        d.clients[client].pid=500; d.clients[client].window_id=123;
        d.clients[client].version=DESK_SHELL_VERSION; d.clients[client].program=DESK_APP_FILES;
        d.buttons=1; d.mouse_x=50; d.mouse_y=70;
        stall_arm(); assert(!desk_shell_drag_begin(&d,client,1,1)); stall_wait_entered();
        dnd_move(250,270);
        if (reused) ++d.clients[client].window_id;
        stall_release(); stall_settle();
        if (reused) assert(!d.sh.dnd.active && !d.sh.dnd.loading);
        else { assert(d.sh.dnd.active && d.sh.dnd.start_x==50 && d.sh.dnd.start_y==70); desk_shell_drag_cancel(&d); }
        stall_destroy();
    }
    puts("PASS deferred Files drag: begin origin retained, recycled source window refused");
    /* fx-deskicons: a Files drag released over the desktop before its manifest was read is dropped there. */
    {
        stall_init(1024,768);
        stall_guard=0; fake_file("/Documents/flick.txt",4,1); stall_guard=1;
        char *paths[]={"/Documents/flick.txt"}; char types[]={'F'};
        assert(!fm_drag_save(&fake_vfs,paths,types,1));
        fake_channel(56); int client=desk_add_client(&d,56); assert(client>=0);
        d.clients[client].window=1; d.clients[client].minimized=2;
        d.clients[client].pid=501; d.clients[client].window_id=124;
        d.clients[client].version=DESK_SHELL_VERSION; d.clients[client].program=DESK_APP_FILES;
        d.buttons=1; d.mouse_x=50; d.mouse_y=70;
        stall_arm(); assert(!desk_shell_drag_begin(&d,client,1,1)); stall_wait_entered();
        dnd_move(600,400); assert(d.sh.dnd.loading);
        d.buttons=0; desk_shell_button(&d,CIUKI_BUTTON_LEFT,0);
        assert(d.sh.dnd.loading && d.sh.dnd.released);
        dnd_move(900,120);   /* the pointer moves on before the disk answers */
        stall_release(); stall_settle();
        for (unsigned i=0;i<200 && named("flick.txt")<0;i++) { d.now_ns+=20000000ull; desk_folder_service(&d); stall_settle(); }
        assert(!d.sh.dnd.active && !d.sh.dnd.loading && d.mouse_x==900 && d.mouse_y==120);
        assert(fake_lookup(DESK_FOLDER "/flick.txt")>=0 && fake_lookup("/Documents/flick.txt")<0);
        int k=named("flick.txt"),gx,gy; assert(k>=3); dnd_cell(600-48,400-24,&gx,&gy);
        assert(d.sh.icons[k].box.x==gx && d.sh.icons[k].box.y==gy);
        puts("PASS fx-deskicons deferred Files drag: a release before the manifest is read drops at the release point");
        stall_destroy();
    }
    /* fx-explorerperf round 3: a drag out of a compressed folder begins at once with a pending data object (its copies
     * are still being extracted, fm_drag_save_pending): the drag stays loading and the object is read again every
     * 100 ms; a release over the desktop meanwhile is the drop, made at its point when the items arrive, as a copy. */
    for (unsigned cancelled=0;cancelled<2;cancelled++) {
        stall_init(1024,768);
        assert(!fm_drag_save_pending(&fake_vfs,4242));
        fake_channel(57); int client=desk_add_client(&d,57); assert(client>=0);
        d.clients[client].window=1; d.clients[client].minimized=2;
        d.clients[client].pid=502; d.clients[client].window_id=125;
        d.clients[client].version=DESK_SHELL_VERSION; d.clients[client].program=DESK_APP_FILES;
        d.buttons=1; d.mouse_x=50; d.mouse_y=70; d.now_ns=folder_clock(CLOCK_MONOTONIC);
        assert(!desk_shell_drag_begin(&d,client,1,1)); stall_settle();
        assert(d.sh.dnd.loading && d.sh.dnd.promised && d.sh.dnd.retry_ns && !d.sh.dnd.active);
        dnd_move(640,420);
        d.buttons=0; desk_shell_button(&d,CIUKI_BUTTON_LEFT,0);
        assert(d.sh.dnd.loading && d.sh.dnd.released);
        dnd_move(900,120);
        for (unsigned k=0;k<3;k++) {   /* still extracting: read again, still loading */
            d.now_ns=d.sh.dnd.retry_ns+1; desk_shell_tick(&d); stall_settle();
            assert(d.sh.dnd.loading && d.sh.dnd.retry_ns);
        }
        if (cancelled) {   /* the copy is cancelled: the object goes and the drag ends, nothing is dropped */
            assert(!fm_drag_withdraw(&fake_vfs,4242));
            d.now_ns=d.sh.dnd.retry_ns+1; desk_shell_tick(&d); stall_settle();
            assert(!d.sh.dnd.loading && !d.sh.dnd.active && named("zipped.txt")<0);
            puts("PASS fx-explorerperf round 3 a pending Files drag whose copy is cancelled ends without a drop");
        } else {
            stall_guard=0; fake_create("/tmp/Temporary Directory 1 for zip.zip",FM_DIR); fake_file("/tmp/Temporary Directory 1 for zip.zip/zipped.txt",5,1); stall_guard=1;
            char *paths[]={"/tmp/Temporary Directory 1 for zip.zip/zipped.txt"}; char types[]={'F'};
            assert(!fm_drag_publish(&fake_vfs,4242,paths,types,1));
            d.now_ns=d.sh.dnd.retry_ns+1; desk_shell_tick(&d); stall_settle();
            for (unsigned i=0;i<200 && named("zipped.txt")<0;i++) { d.now_ns+=20000000ull; desk_folder_service(&d); stall_settle(); }
            assert(!d.sh.dnd.active && !d.sh.dnd.loading && d.mouse_x==900 && d.mouse_y==120);
            assert(fake_lookup(DESK_FOLDER "/zipped.txt")>=0 && fake_lookup("/tmp/Temporary Directory 1 for zip.zip/zipped.txt")>=0);   /* copied */
            int k=named("zipped.txt"),gx,gy; assert(k>=3); dnd_cell(640-48,420-24,&gx,&gy);
            assert(d.sh.icons[k].box.x==gx && d.sh.icons[k].box.y==gy);
            puts("PASS fx-explorerperf round 3 a pending Files drag released on the desktop is copied there, at the release point, when its items arrive");
        }
        stall_destroy();
    }
    /* fx-explorerperf round 4 (Windows XP): the drag's object names its items (fm_drag_save_promise), so the drag starts
     * at once with them (image, targets, copy only); its drop asks the source for the data (DRAG_END with the effect)
     * and the desktop stays usable while the source extracts; the copies are dropped at the release point when they
     * arrive; a withdrawn object (the copy cancelled) ends it without a drop. */
    for (unsigned cancelled=0;cancelled<2;cancelled++) {
        stall_init(1024,768);
        char *named_items[]={"/Documents/zip.zip/zipped.txt"}; char named_types[]={'F'};
        assert(!fm_drag_save_promise(&fake_vfs,4343,named_items,named_types,1));
        fake_channel(58); int client=desk_add_client(&d,58); assert(client>=0);
        d.clients[client].window=1; d.clients[client].minimized=2;
        d.clients[client].pid=503; d.clients[client].window_id=126;
        d.clients[client].version=DESK_SHELL_VERSION; d.clients[client].program=DESK_APP_FILES;
        d.buttons=1; d.mouse_x=50; d.mouse_y=70; d.now_ns=folder_clock(CLOCK_MONOTONIC);
        assert(!desk_shell_drag_begin(&d,client,1,1)); stall_settle();
        /* round 5 (writable compressed folders): the source offers Copy and Move; a plain drag still copies, Shift moves */
        assert(d.sh.dnd.active && !d.sh.dnd.loading && d.sh.dnd.promised && d.sh.dnd.virtual_items && d.sh.dnd.count==1 &&
               d.sh.dnd.items && d.sh.dnd.source_allowed==(FM_EFFECT_COPY|FM_EFFECT_MOVE));
        d.sh.modifiers=DU_SHIFT; dnd_move(641,421);
        assert(d.sh.dnd.kind==SH_DROP_DESKTOP && d.sh.dnd.effect==FM_EFFECT_MOVE);   /* round 5: Shift moves it out of the archive */
        d.sh.modifiers=0;
        dnd_move(640,420);
        assert(d.sh.dnd.kind==SH_DROP_DESKTOP && d.sh.dnd.effect==FM_EFFECT_COPY && d.sh.dnd.image.w);   /* the drag image, a copy */
        unsigned sent=fake_sent;
        d.buttons=0; desk_shell_button(&d,CIUKI_BUTTON_LEFT,0); desk_flush(&d,client);
        int asked=0;
        for (unsigned i=sent;i<fake_sent;i++) if (fake_destinations[i]==58 && fake_messages[i].data[1]==DESK_DRAG_END && desk_get32(fake_messages[i].data+4)==FM_EFFECT_COPY) asked++;
        assert(asked==1 && !d.sh.dnd.active && !d.sh.dnd.loading && d.sh.dnd_render.pending);
        dnd_move(900,120);
        for (unsigned k=0;k<3;k++) {   /* still extracting: read again, the desktop free between the reads */
            d.now_ns=d.sh.dnd_render.at+1; desk_shell_tick(&d); stall_settle();
            assert(d.sh.dnd_render.pending && !d.sh.dnd.active && !d.sh.dnd.loading);
        }
        if (cancelled) {
            assert(!fm_drag_withdraw(&fake_vfs,4343));
            d.now_ns=d.sh.dnd_render.at+1; desk_shell_tick(&d); stall_settle();
            assert(!d.sh.dnd_render.pending && !d.sh.dnd.loading && !d.sh.dnd.active && named("zipped.txt")<0);
            puts("PASS fx-explorerperf round 4 a dropped compressed-folder item whose copy is cancelled ends without a drop");
        } else {
            stall_guard=0; fake_create("/tmp/Temporary Directory 2 for zip.zip",FM_DIR); fake_file("/tmp/Temporary Directory 2 for zip.zip/zipped.txt",5,1); stall_guard=1;
            char *paths[]={"/tmp/Temporary Directory 2 for zip.zip/zipped.txt"}; char types[]={'F'};
            assert(!fm_drag_publish(&fake_vfs,4343,paths,types,1));
            sent=fake_sent;
            d.now_ns=d.sh.dnd_render.at+1; desk_shell_tick(&d); stall_settle();
            for (unsigned i=0;i<200 && named("zipped.txt")<0;i++) { d.now_ns+=20000000ull; desk_folder_service(&d); stall_settle(); }
            desk_flush(&d,client);
            assert(!d.sh.dnd_render.pending && !d.sh.dnd.active && !d.sh.dnd.loading && d.mouse_x==900 && d.mouse_y==120);
            assert(fake_lookup(DESK_FOLDER "/zipped.txt")>=0 && fake_lookup("/tmp/Temporary Directory 2 for zip.zip/zipped.txt")>=0);   /* copied */
            int k=named("zipped.txt"),gx,gy; assert(k>=3); dnd_cell(640-48,420-24,&gx,&gy);
            assert(d.sh.icons[k].box.x==gx && d.sh.icons[k].box.y==gy);
            asked=0; for (unsigned i=sent;i<fake_sent;i++) if (fake_destinations[i]==58 && fake_messages[i].data[1]==DESK_DRAG_END) asked++;
            assert(asked==1);   /* the drop's ordinary DRAG_END (performed), which starts nothing more at the source */
            puts("PASS fx-explorerperf round 4 a compressed-folder drag starts at once with its items, its drop asks for the data and the copies land at the release point");
        }
        stall_destroy();
    }
}
static void deskstall_cases(void)
{
    stall_init(320,240);
    /* No automatic poll is submitted while a command owns its snapshot. */
    stall_arm(); command(DF_REFRESH,-1); stall_turns("refresh");
    stall_arm(); command(DF_FOLDER,-1); stall_turns("new-folder");
    assert(fake_lookup(DESK_FOLDER "/New Folder")>=0); d.sh.folder->editing=-1;
    int source=named("source.txt"); assert(source>=3);
    strcpy(d.sh.folder->edit,"renamed.txt");
    stall_arm(); command(DF_RENAME,source-3); stall_turns("rename");
    assert(fake_lookup(DESK_FOLDER "/renamed.txt")>=0);
    source=named("renamed.txt"); assert(source>=3);
    stall_arm(); command(DF_COPY,source-3); stall_turns("clipboard");
    stall_arm(); command(DF_SHORTCUT,source-3); stall_turns("shortcut");
    desk_folder_shortcut_begin(&d);
    stall_arm(); desk_folder_shortcut_action(&d,1); stall_turns("browse");
    assert(d.sh.folder->wizard==3);
    /* A late result after Cancel cannot reopen the wizard/browser. */
    desk_folder_shortcut_action(&d,4); assert(d.sh.folder->wizard==1);
    stall_arm(); desk_folder_shortcut_action(&d,1); stall_wait_entered();
    desk_folder_shortcut_close(&d); stall_release(); stall_settle();
    assert(!d.sh.folder->wizard && !d.sh.folder->picker);
    /* Delete's policy and type probe run on a worker before asking Yes/No. */
    source=named("renamed.txt"); assert(source>=3);
    stall_arm(); command(DF_DELETE,source-3); stall_turns("delete-policy");
    assert(d.sh.confirm); desk_folder_cancelled(&d); d.sh.confirm=0;
    close_message();
    strcpy(d.programs[0].name,"files"); strcpy(d.programs[0].path,"/Programs/files"); d.program_count=1;
    char *selected[]={DESK_FOLDER "/renamed.txt",DESK_FOLDER "/New Folder"};
    struct desk_file_item selected_items[2];
    for (unsigned i=0;i<2;i++) assert(!desk_folder_capture_path(&d,selected[i],&selected_items[i]));
    stall_arm(); assert(!desk_folder_selection_handoff(&d,selected_items,2,FILES_COPY_TO)); stall_turns("selection-handoff");
    assert(!strcmp(program,"files") && strstr(launched,"--file-action=") && strchr(launched,'@'));
    /* A source's existing manifest is read on the action worker. */
    char types[]={'F','D'}; assert(!fm_drag_save(&fake_vfs,selected,types,2));
    fake_channel(55); int client=desk_add_client(&d,55); assert(client>=0);
    d.clients[client].window=1; d.clients[client].minimized=2; d.clients[client].pid=500;
    d.clients[client].version=DESK_SHELL_VERSION; d.clients[client].program=DESK_APP_FILES;
    d.buttons=1;
    stall_arm(); assert(!desk_shell_drag_begin(&d,client,1,2)); stall_turns("drag-manifest");
    assert(d.sh.dnd.active && d.sh.dnd.count==2); desk_shell_drag_cancel(&d); d.buttons=0;
    assert(stall_wakes);
    stall_destroy();
}
