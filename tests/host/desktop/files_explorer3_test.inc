/* SPDX-License-Identifier: MIT -- regression cases for the review's downgraded rows. */
#include "../../../apps/files/l10n.h"
static int third_fault, third_errno, third_calls;
static int third_mkdir(void *ctx,const char *path)
{
    if (third_fault==1) { third_calls++; return -third_errno; }
    return fake_vfs.mkdir(ctx,path);
}
static int third_rename(void *ctx,const char *from,const char *to)
{
    if (third_fault==2 && !strcmp(from,"/Documents/old.txt")) { third_calls++; return -third_errno; }
    return fake_vfs.rename(ctx,from,to);
}
static int third_open(void *ctx,const char *path,int mode)
{
    if (third_fault==3 && mode) { third_calls++; return -third_errno; }
    return fake_vfs.open(ctx,path,mode);
}
static void third_start(const char *path)
{
    struct fm_vfs fs=fake_vfs; fs.mkdir=third_mkdir; fs.rename=third_rename; fs.open=third_open;
    third_fault=0; third_calls=0;
    memset(&app,0,sizeof(app)); du_init(&ui,pixels,760,520);
    assert(!files_setup(&app,&ui,&fs,path));
}
static void third_errors(void)
{
    const int errors[]={EBUSY,ENOSPC,EROFS,EACCES,EPERM};
    for (unsigned i=0;i<5;i++) {
        fake_image_tree(); fake_file("/Documents/old.txt",4,1); third_start("/Documents");
        third_errno=errors[i]; third_fault=1; activate(12); assert(du_dialog_id(&ui)==261 && third_calls==1);
        third_fault=0; dialog_pick(0); assert(app.rename_index>=0); key(DU_KEY_ESC);
        third_fault=3; third_calls=0; activate(13); assert(du_dialog_id(&ui)==261 && third_calls==1);
        key(DU_KEY_ESC); assert(app.rename_index<0);
        third_fault=2; third_calls=0;
        int at=find("old.txt"); assert(at>=0); fm_select(&app.model,(unsigned)at,0); files_update(&app); du_focus(&ui,LIST);
        activate(14); du_set_text(widget(109),"renamed.txt"); key(DU_KEY_ENTER);
        assert(du_dialog_id(&ui)==261 && third_calls==1);
        third_fault=0; dialog_pick(0); assert(fake_lookup("/Documents/renamed.txt")>=0 && fake_lookup("/Documents/old.txt")<0);
        files_destroy(&app); fake_assert_clean();
    }
    puts("PASS fx-explorer3 operation policy: all five errors, inline rename, folder/file creation, Retry and Cancel");
}
static int third_rb_retry(void *ctx,int error)
{ (void)ctx; assert(error==-ENOSPC); third_fault=0; third_calls++; return 1; }
static uint64_t third_capacity(char drive) { (void)drive; return UINT64_C(100000000); }
static void third_recycle(void)
{
    fake_image_tree(); fake_file("/Documents/victim.txt",10,1);
    struct fm_vfs fs=fake_vfs; fs.mkdir=third_mkdir;
    struct fm_job *j=calloc(1,sizeof(*j)); assert(j);
    struct rb_policy policy; rb_policy_default(&policy); rb_capacity_hook=third_capacity;
    char *paths[]={"/Documents/victim.txt"};
    assert(!rb_delete_job(j,&fs,paths,1,&policy,1u<<2,0));
    j->retry_io=third_rb_retry; third_fault=1; third_errno=ENOSPC; third_calls=0;
    for (unsigned i=0;j->state==FM_RUNNING && i<10000;i++) fm_job_step(j);
    assert(j->state==FM_DONE && third_calls>=2 && fake_lookup(paths[0])<0);
    fm_job_destroy(j); free(j); rb_capacity_hook=NULL; fake_assert_clean();
    puts("PASS fx-explorer3 Recycle preparation: failed mkdir retries its boundary, reserved names and deletion complete once");
}
static void third_focus_toolbar(void)
{
    fake_image_tree(); fake_create("/Documents/Sub",FM_DIR); start("/Documents"); app.spawn=spawn;
    parity_tree_select("/Documents/Sub"); fm_select_none(&app.model); du_focus(&ui,LIST); files_update(&app);
    assert(widget(COPY)->disabled); key(0x40); key(0x40); assert(du_focused(&ui)==TREE);
    assert(!widget(CUT)->disabled && !widget(COPY)->disabled && !widget(7)->disabled);
    assert(!(app.file_items[item_index(app.file_items,ui.menus[0].count,14)].flags&DU_ITEM_DISABLED));
    du_focus(&ui,LIST); files_update(&app); assert(widget(COPY)->disabled);
    for (unsigned i=0;i<ui.count && du_focused(&ui)!=TREE;i++) chord(DU_KEY_LSHIFT,DU_KEY_TAB);
    assert(du_focused(&ui)==TREE);
    du_tick(&ui,++clock_ns); assert(!widget(COPY)->disabled);
    for (unsigned i=0;i<app.menus[1].count;i++) if (app.edit_items[i].id==CUT || app.edit_items[i].id==COPY) assert(!(app.edit_items[i].flags&DU_ITEM_DISABLED));
    press_widget(CUT); assert(app.model.cut && app.model.clipboard_count==1);
    du_focus(&ui,TREE); press_widget(7); assert(du_dialog_id(&ui)==200); key(DU_KEY_ESC);
    parity_tree_select("/Documents/Sub"); du_focus(&ui,TREE); files_update(&app); press_widget(COPY); assert(app.model.clipboard_count==1 && !strcmp(app.model.clipboard[0],"/Documents/Sub"));
    du_focus(&ui,TREE); activate(14); assert(app.rename_index>=0); key(DU_KEY_ESC);
    assert(!files_navigate(&app,FM_COMPUTER));
    int computer=parity_node(FM_COMPUTER); assert(computer>=0); widget(TREE)->active=(unsigned)computer;
    du_focus(&ui,TREE); fm_select_none(&app.model); files_update(&app);
    assert(!widget(8)->disabled);
    chord(DU_KEY_LALT,DU_KEY_ENTER); assert(!strcmp(spawned[0],"/Programs/control") && !strcmp(spawned[1],"--panel=system"));
    for (unsigned size=0;size<4;size++) {
        const int widths[]={600,620,680,760}; ui.canvas.width=widths[size];
        app.navigation.hidden|=FM_SHOW_MAP_DRIVE; files_layout(&app);
        const int buttons[]={1,2,3,FILES_UNDO,390,391,4,5,6,7,8,9};
        for (unsigned k=0;k<sizeof(buttons)/sizeof(*buttons);k++) {
            struct du_widget *w=widget(buttons[k]); assert(!w->hidden && w->box.x>=0 && w->box.x+w->box.w<=widths[size]);
            assert(w->box.y+w->box.h<widget(ADDRESS)->box.y);
        }
    }
    files_destroy(&app); fake_assert_clean();
    puts("PASS fx-explorer3 focused commands and toolbar: tree Cut/Copy/Delete/Rename, Computer Properties/Alt+Enter, 600/620/680/760 bounds with Map buttons");
}
static void third_addresses(void)
{
    fake_image_tree(); fake_create("/Documents/Étage",FM_DIR); fake_file("/Documents/Étage/È.txt",3,1);
    start("/Documents"); char out[FM_PATH]; int directory=1;
    assert(!fm_address_resolve(&app.model,"C:\\documents\\étage\\è.txt",out,&directory) && !directory && !strcmp(out,"/Documents/Étage/È.txt"));
    du_set_text(widget(ADDRESS),"Étage"); struct du_event enter={.type=DU_EV_COMMIT,.id=ADDRESS}; files_event(&ui,&enter,&app);
    assert(!strcmp(app.model.path,"/Documents/Étage"));
    assert(!fm_address_resolve(&app.model,"..",out,&directory) && !strcmp(out,"/Documents"));
    du_set_text(widget(ADDRESS),".."); files_event(&ui,&enter,&app); assert(!strcmp(app.model.path,"/Documents"));
    assert(!files_navigate(&app,FM_RECYCLE)); char label[FM_PATH]; strcpy(label,widget(ADDRESS)->text);
    files_event(&ui,&enter,&app); assert(!strcmp(app.model.path,FM_RECYCLE) && !du_dialog_id(&ui));
    key(DU_KEY_F4); int found=0;
    for (unsigned i=0;i<app.navigation.count;i++) if (!strcmp(app.navigation.addresses[i],FM_RECYCLE)) { assert(!strcmp(app.address_text[i],label)); found=1; }
    assert(found); key(DU_KEY_ESC);
    du_focus(&ui,LIST); app.network_view=parity_network_view; assert(!files_navigate(&app,FM_ENTIRE_NETWORK "/OFFICE"));
    assert(!strcmp(widget(ADDRESS)->text,"OFFICE"));
    files_event(&ui,&enter,&app); assert(!strcmp(app.model.path,FM_ENTIRE_NETWORK "/OFFICE") && !du_dialog_id(&ui));
    files_destroy(&app); fake_assert_clean();
    puts("PASS fx-explorer3 addresses: relative/dot paths, accented parent case, localized Bin/history, workgroup round-trip");
}
static pthread_t third_ui_thread;
static int third_space(unsigned drive,struct ciuki_media_space *space)
{
    assert(!pthread_equal(pthread_self(),third_ui_thread));
    *space=(struct ciuki_media_space){.cluster_bytes=1024,.total_clusters=drive==2?300:100,.free_clusters=drive==2?5:80}; return 0;
}
static void third_text_sort_find(void)
{
    fake_image_tree(); char name[300]; unsigned n=0;
    for (unsigned i=0;i<100;i++) { name[n++]=(char)0xc3; name[n++]=(char)0xa9; }
    strcpy(name+n,".txt"); char path[FM_PATH]; assert(!fm_join(path,"/Documents",name)); fake_file(path,3,1);
    start("/Documents"); int index=find(name); assert(index>=0); app.model.hide_extensions=1;
    struct fm_entry *e=&app.model.entries[index]; e->registered=1;
    static char long_type[260]; memset(long_type,'x',sizeof(long_type)-3); strcpy(long_type+sizeof(long_type)-3,"é");
    e->registered_type=fm_type_intern(long_type);   /* filesperf3: an interned name */
    char type[260]; strcpy(type,e->registered_type); files_update(&app);
    assert(strlen(app.rows[index].text[0])==n && !memcmp(app.rows[index].text[0],name,n));
    assert(!strcmp(files_row_type(&app,index),type));
    files_destroy(&app);
    fake_create("/mnt",FM_DIR); fake_create("/mnt/d",FM_DIR); start(FM_COMPUTER); third_ui_thread=pthread_self(); app.media_space=third_space; activate(REFRESH);
    fm_sort(&app.model,1,0); files_update(&app); assert(find("D:")<find("C:"));
    fm_sort(&app.model,1,1); files_update(&app); assert(find("C:")<find("D:"));
    fm_sort(&app.model,3,0); files_update(&app); assert(find("C:")<find("D:"));
    fm_sort(&app.model,3,1); files_update(&app); assert(find("D:")<find("C:"));
    strcpy(app.remote_drives[3],"\\\\SERVER\\GAMES"); files_update(&app);
    index=find("D:"); assert(index>=0 && strstr(app.rows[index].text[0],"SERVER") && !strcmp(files_row_type(&app,index),_("Network Drive")));
    files_destroy(&app);
    fake_reset(); fake_create("/",FM_DIR); fake_file("/aa.txt",1,1); fake_file("/ab.txt",1,1); fake_file("/ac.txt",1,1);
    struct fm_model *m=calloc(1,sizeof(*m)); assert(m); fm_init(m,&fake_vfs); assert(!fm_navigate(m,"/")); m->active=1;
    assert(fm_find(m,'a',UINT64_C(2000000000))==2);
    /* fx-uninst32: a listing nothing was chosen in has no current row; the first letter selects the first
     * matching row, row 0 included (it used to skip it for ab.txt), and the run goes on from that row. */
    assert(!fm_navigate(m,"/") && !m->active && !m->anchor && !fm_selected(m,NULL));
    assert(fm_find(m,'a',UINT64_C(6000000000))==0 && m->entries[0].selected);
    assert(fm_find(m,'b',UINT64_C(6100000000))==1);            /* "ab" */
    assert(!fm_navigate(m,"/"));
    assert(fm_find(m,'a',UINT64_C(9000000000))==0);
    assert(fm_find(m,'a',UINT64_C(9100000000))==1);            /* "aa": the next row starting with a */
    assert(fm_find(m,'a',UINT64_C(9200000000))==2);
    assert(fm_find(m,'a',UINT64_C(9300000000))==0);            /* and round */
    fm_destroy(m); free(m); fake_assert_clean();
    puts("PASS fx-explorer3 details/sort/typeahead: complete UTF-8 Name/Type, actual capacity/free both directions, network labels/type, fresh search after focus");
}
static void third_unicode_search_drop(void)
{
    assert(fm_search_name("?.txt","è.txt") && fm_search_name("É*","école.txt") && fm_search_name("ÉCOLE","école.txt"));
    fake_image_tree(); int file=fake_file("/Documents/è.txt",4100,0); assert(file>=0);
    memset(fake_nodes[file].data,'x',4100); memcpy(fake_nodes[file].data+4095,"ÉCO",4);
    struct fm_model *m=calloc(1,sizeof(*m)); assert(m); fm_init(m,&fake_vfs);
    struct fm_search_query q={.named="?.txt",.containing="éco",.look_in="/Documents"}; assert(!fm_search(m,&q) && m->count==1);
    int64_t iso,local; assert(!fm_search_date("2026-11-15",0,&iso));
    if (ciuki_intl_language()==CIUKI_LANG_IT) assert(!fm_search_date("15/11/2026",0,&local) && iso==local);
    fm_destroy(m); free(m);
    char *paths[]={"//SERVER/SHARE/a"};
    assert(fm_drop_paths_effect(paths,"D",1,"//server/share/b",0,FM_EFFECTS)==FM_EFFECT_MOVE);
    assert(fm_drop_paths_effect(paths,"D",1,"//server/other/b",0,FM_EFFECTS)==FM_EFFECT_COPY);
    assert(fm_drop_paths_effect(paths,"D",1,"//server/share/b",FM_KEY_CTRL,FM_EFFECTS)==FM_EFFECT_COPY);
    assert(fm_drop_paths_effect(paths,"D",1,"//server/share/b",FM_KEY_CTRL|FM_KEY_SHIFT,FM_EFFECTS)==FM_EFFECT_LINK);
    fake_assert_clean();
    puts("PASS fx-explorer3 Find/UNC: Unicode wildcard scalar and text across read boundary, Italian date, same-share move and other-share copy");
}
static int third_drag_begin(struct files_app *a,int button,unsigned count)
{ (void)a; assert(button==2 && count==1); return 0; }
static void third_shell_drag(void)
{
    fake_image_tree(); start(FM_COMPUTER); app.drag_begin=third_drag_begin;
    int at=find("C:"); assert(at>=0); fm_select(&app.model,(unsigned)at,0); files_update(&app);
    struct du_event drag={.type=DU_EV_DRAG,.id=LIST,.index=at,.key=2}; files_event(&ui,&drag,&app);
    char **paths=NULL,*types=NULL; unsigned count=0; assert(!fm_drag_load(&app.model.fs,&paths,&types,&count));
    assert(count==1 && types[0]=='S' && fm_drop_paths_effect(paths,types,count,"/Documents",0,FM_EFFECTS)==FM_EFFECT_LINK);
    struct desk_launch_record *record=calloc(1,sizeof(*record)); assert(record);
    assert(!fm_link_read(&app.model.fs,paths[0],record) && !strcmp(record->target,"/Programs/files") && !strcmp(record->arguments,"\"/\""));
    assert(!files_navigate(&app,"/Documents")); assert(!fm_link_selection(&app.model,paths,count));
    fm_drag_free(paths,types,count);
    assert(!files_navigate(&app,FM_CONTROL)); assert(app.model.count);
    unsigned panel=0;
    while (panel<app.model.count && !fm_entry_shell(&app.model,panel)->program[0]) panel++;
    assert(panel<app.model.count); const struct fm_shell_item *item=fm_entry_shell(&app.model,panel);
    char program[FM_PATH],argument[FM_PATH]; strcpy(program,item->program); strcpy(argument,item->argument[0]);
    fm_select(&app.model,panel,0); files_update(&app); drag.index=(int)panel; files_event(&ui,&drag,&app);
    paths=NULL; types=NULL; count=0; assert(!fm_drag_load(&app.model.fs,&paths,&types,&count));
    assert(count==1 && types[0]=='S' && !fm_link_read(&app.model.fs,paths[0],record));
    assert(!strcmp(record->target,program) && strstr(record->arguments,argument));
    fm_drag_free(paths,types,count); free(record); files_destroy(&app); fake_assert_clean();
    puts("PASS fx-explorer3 shell drag: right-drag drive and namespace applet serialize argument-preserving link-only objects and create destination shortcuts");
}
static void third_find_window(void)
{
    fake_image_tree(); fake_file("/Documents/è.txt",10,1); start("/Documents");
    app.spawn=spawn; key(FM_FIND_KEY);
    assert(!strcmp(spawned[0],"/Programs/files") && !strcmp(spawned[1],"find:/Documents") && !app.find_window && !du_dialog_id(&ui));
    app.spawn=NULL;
    key(FM_FIND_KEY); assert(app.find_window && app.find_form && !du_dialog_id(&ui));
    assert(widget(150)->kind==DU_TABS && widget(150)->count==3);
    du_set_text(widget(131),"?.txt");
    struct du_event tab={.type=DU_EV_SELECT,.id=150,.index=2}; files_event(&ui,&tab,&app);
    assert(app.find_page==2 && !strcmp(app.find_edit.named,"?.txt"));
    tab.index=1; files_event(&ui,&tab,&app); assert(app.find_page==1);
    if (ciuki_intl_language()==CIUKI_LANG_IT) du_set_text(widget(131),"01/01/2020");
    else du_set_text(widget(131),"2020-01-01");
    frame("explorer3-find-date"); tab.index=0; files_event(&ui,&tab,&app);
    assert(!strcmp(widget(131)->text,"?.txt")); activate(124);
    assert(app.model.searching && app.model.count==1 && !du_dialog_id(&ui) && !widget(150)->hidden && !widget(131)->hidden);
    assert(app.model.query.date_from_set);
    assert(!strcmp(widget(131)->text,"?.txt")); frame("explorer3-find-retained");
    files_destroy(&app); fake_assert_clean();
    puts("PASS fx-explorer3 Find window: directly selectable tabs, retained edits and criteria above live results");
}
static void third_tree_band(void)
{
    fake_image_tree();
    fake_create("/Documents/Desktop/Outside",FM_DIR); fake_create("/Documents/Desktop/Outside/Below",FM_DIR);
    fake_create("/mnt",FM_DIR); fake_create("/mnt/d",FM_DIR); fake_create("/mnt/d/Elsewhere",FM_DIR);
    for (unsigned i=0;i<30;i++) { char path[FM_PATH]; snprintf(path,sizeof(path),"/Documents/A very long folder name requiring horizontal scrolling %02u",i); fake_create(path,FM_DIR); }
    start("/Documents"); du_focus(&ui,TREE);
    unsigned active=widget(TREE)->active; char here[FM_PATH]; strcpy(here,app.model.path);
    int old=widget(TREE)->scroll; chord(DU_KEY_LCTRL,DU_KEY_DOWN);
    assert(widget(TREE)->active==active && !strcmp(app.model.path,here) && widget(TREE)->scroll>old);
    chord(DU_KEY_LCTRL,DU_KEY_RIGHT); assert(widget(TREE)->active==active && widget(TREE)->hscroll>0 && !strcmp(app.model.path,here));
    struct du_rect tree_body=du_list_body(widget(TREE)); du_render(&ui);
    assert(pixels[(tree_body.y+tree_body.h+3)*760+tree_body.x+4]!=DU_WINDOW);
    frame("explorer3-tree-scroll");
    parity_tree_select("/"); du_focus(&ui,TREE); key(0x37);
    int other_drive=-1;
    for (unsigned i=0;i<app.tree_count;i++) if (app.tree[i].kind==FILES_NODE_DRIVE && !strcmp(app.tree[i].path,"/mnt/d")) other_drive=(int)i;
    assert(other_drive>=0 && !app.tree[other_drive].expanded);
    parity_tree_select(FM_COMPUTER); du_focus(&ui,TREE); key(0x37);
    int network=parity_node(FM_NETWORK); assert(network>=0 && !app.tree[network].expanded);
    unsigned outside=0;
    for (unsigned i=0;i<app.tree_count;i++) if (!strcmp(app.tree[i].path,"/Documents/Desktop/Outside") && app.tree[i].depth==1) { assert(!app.tree[i].expanded); outside++; }
    assert(outside==1);
    unsigned expanded=0; for (unsigned i=0;i<app.tree_count;i++) expanded+=app.tree[i].expanded!=0;
    activate(REFRESH);
    unsigned refreshed=0; for (unsigned i=0;i<app.tree_count;i++) refreshed+=app.tree[i].expanded!=0;
    assert(refreshed==expanded);
    parity_tree_select("/Documents/Desktop"); du_focus(&ui,TREE); key(0x37);
    assert(app.tree[parity_node(FM_NETWORK)].expanded);
    outside=0;
    for (unsigned i=0;i<app.tree_count;i++) if (!strcmp(app.tree[i].path,"/Documents/Desktop/Outside") && app.tree[i].branch==0) { assert(app.tree[i].expanded); outside++; }
    assert(outside==1); files_destroy(&app);
    fake_image_tree(); fake_file("/Documents/a.txt",1,1); fake_file("/Documents/b.txt",1,1); start("/Documents");
    int a=find("a.txt"),b=find("b.txt"); assert(a>=0 && b>=0); fm_select(&app.model,(unsigned)a,0); fm_select(&app.model,(unsigned)b,DU_CTRL);
    files_update(&app); du_focus(&ui,LIST);
    struct du_rect body=du_list_body(widget(LIST)); motion(body.x+body.w-24,body.y+8); button(1);
    assert(widget(LIST)->band); motion(body.x+40,body.y+DU_ROW+8); key(DU_KEY_ESC);
    assert(!widget(LIST)->band && ui.capture<0 && fm_selected(&app.model,NULL)==2 && app.model.entries[a].selected && app.model.entries[b].selected);
    widget(LIST)->columns[0].width=1500; body=du_list_body(widget(LIST));
    int horizontal=widget(LIST)->hscroll;
    assert(du_list_autoscroll(&ui,widget(LIST),body.x+body.w-1,body.y+body.h/2));
    assert(widget(LIST)->hscroll>horizontal); files_destroy(&app); fake_assert_clean();
    puts("PASS fx-explorer3 tree/marquee: Computer-only star, Ctrl arrows retain selection while scrolling both axes, Escape restores band selection, Details horizontal edge scroll");
}
static void third_cascades(void)
{
    fake_image_tree(); fake_file("/Documents/a.txt",1,1); start("/Documents");
    int sendto=fake_lookup(FM_SENDTO);
    cascade_click(0,950,12); assert(app.rename_index>=0); key(DU_KEY_ESC);
    fm_select_name(&app.model,"a.txt",0); du_focus(&ui,LIST); files_update(&app);
    cascade_click(0,FILES_SEND_TO,400);
    assert(fake_lookup(FM_SENDTO)==sendto);
    int links=0; for (unsigned i=0;i<FAKE_NODES;i++) if (fake_nodes[i].live && strstr(fake_nodes[i].path,"/Documents/Desktop/") && strstr(fake_nodes[i].path,".lnk")) links++;
    assert(links==1);
    cascade_click(2,360,22); assert(app.model.sort==1);
    app.spawn=spawn; files_update(&app);
    int parent=item_index(app.find_sub_items,3,FIND_COMPUTER); assert(parent>=0 && !(app.find_sub_items[parent].flags&DU_ITEM_DISABLED));
    cascade_click(5,TOOLS_FIND,FIND_COMPUTER); assert(!strcmp(spawned[0],"/Programs/files") && !strcmp(spawned[1],"computer:"));
    files_destroy(&app); fake_assert_clean();
    puts("PASS fx-explorer3 cascades/native Find Computer: New, Send To and Arrange mouse hierarchy, native launcher without network_command");
}
static void third_bin_find(void)
{
    fake_image_tree(); struct fm_model *m=calloc(1,sizeof(*m)); assert(m); fm_init(m,&fake_vfs);
    strcpy(m->path,FM_RECYCLE); m->entries=fm_entries_resize(NULL,1); m->bin=calloc(1,sizeof(*m->bin)); assert(m->entries && m->bin);
    memset(m->entries,0,sizeof(*m->entries)); m->entries[0].name=fm_entries_name(m->entries,"Dc0.txt");
    m->count=m->bin_count=1; m->entries[0].bin=1;
    strcpy(m->bin[0].stored,"Dc0.txt"); strcpy(m->bin[0].original,"C:\\Documents\\Élan.txt");
    assert(fm_find(m,0xe9,UINT64_C(2000000000))==0);
    fm_destroy(m); free(m);
    char *old_profile=getenv("USERPROFILE") ? strdup(getenv("USERPROFILE")) : NULL;
    assert(!setenv("USERPROFILE","/CiukiOS/Users/Alice",1));
    fake_create("/CiukiOS",FM_DIR); fake_create("/CiukiOS/Users",FM_DIR); fake_create("/CiukiOS/Users/Alice",FM_DIR);
    fake_create("/CiukiOS/Users/Alice/Pictures",FM_DIR); fake_create("/CiukiOS/Users/Alice/Desktop",FM_DIR);
    start("/CiukiOS/Users/Alice"); int pictures=find("Pictures"); assert(pictures>=0);
    if (ciuki_intl_language()==CIUKI_LANG_IT) {
        assert(strcmp(app.rows[pictures].text[0],"Pictures"));
        struct du_event key={.type=DU_EV_KEY,.id=LIST,.ch=(unsigned char)app.rows[pictures].text[0][0]};
        du_focus(&ui,LIST); ui.now=UINT64_C(2000000000); files_event(&ui,&key,&app); assert(app.model.active==(unsigned)pictures);
    }
    files_destroy(&app); fake_assert_clean();
    if (old_profile) { assert(!setenv("USERPROFILE",old_profile,1)); free(old_profile); } else assert(!unsetenv("USERPROFILE"));
    puts("PASS fx-explorer3 displayed-name typeahead: original Recycle name and localized known-folder label");
}
static void third_pass_tests(void)
{
    third_errors(); third_recycle(); third_focus_toolbar(); third_addresses();
    third_text_sort_find(); third_unicode_search_drop(); third_shell_drag(); third_find_window();
    third_tree_band(); third_cascades(); third_bin_find();
}
