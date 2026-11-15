/* SPDX-License-Identifier: MIT -- exercised through the production controller,
 * toolkit input, asynchronous worker and the real persistent model. */
static unsigned parity_layout_errors;
void ciuki_layout_audit(const struct du_widget *,unsigned,struct du_rect);
void ciuki_text_audit(const char *kind,const char *text,size_t chars,int x,int y,int need,int h,int cx,int cy,int have,int ch)
{
    (void)chars; (void)x; (void)y; (void)h; (void)cx; (void)cy; (void)ch;
    fprintf(stderr,"MODEL %s need=%d have=%d %s\n",kind,need,have,text); parity_layout_errors++;
}
static void parity_dialog_frame(const char *name)
{
    unsigned before=parity_layout_errors;
    ciuki_layout_audit(ui.dialog.items,ui.dialog.count,ui.dialog.box);
    for (unsigned i=0;i<ui.dialog.count;i++) {
        struct du_widget *w=&ui.dialog.items[i];
        if (w->hidden || (w->kind!=DU_BUTTON && w->kind!=DU_RADIO && w->kind!=DU_CHECKBOX)) continue;
        int need=du_label_width(w->text)+(w->kind==DU_BUTTON?8:19);
        if (need>w->box.w) ciuki_text_audit("caption",w->text,0,0,0,need,0,0,0,w->box.w,0);
    }
    frame(name); assert(parity_layout_errors==before);
}
static void parity_tab(unsigned page)
{
    struct du_widget *tabs=&ui.dialog.items[3];
    for (int x=tabs->box.x;x<tabs->box.x+tabs->box.w;x++) if (du_tabs_hit(tabs,x,tabs->box.y+8)==(int)page) {
        click(x+2,tabs->box.y+8); assert(tabs->active==page); return;
    }
    assert(0);
}
static int parity_node(const char *path)
{ for (unsigned i=0;i<app.tree_count;i++) if (!strcmp(app.tree[i].path,path)) return (int)i; return -1; }
static void parity_unicode(void)
{
    fake_image_tree(); fake_file("/Documents/École.txt",3,1); fake_file("/Documents/étude.txt",5,1); fake_file("/Documents/Èra.txt",7,1);
    start("/Documents"); du_focus(&ui,LIST);
    struct du_event e={.type=DU_EV_KEY,.id=LIST,.ch=0xc9}; ui.now=1000000000;
    files_event(&ui,&e,&app); assert(!strcmp(app.model.entries[app.model.active].name,"École.txt"));
    ui.now+=10000000; e.ch=0xe9; files_event(&ui,&e,&app); assert(!strcmp(app.model.entries[app.model.active].name,"étude.txt"));
    ui.now+=2000000000; e.ch=0xc8; files_event(&ui,&e,&app); assert(!strcmp(app.model.entries[app.model.active].name,"Èra.txt"));
    assert(fm_find(&app.model,0xd800,ui.now)==-EINVAL);
    assert(fm_find(&app.model,0x110000,ui.now)==-EINVAL);
    struct fm_completions c; assert(!fm_complete(&app.model,"C:\\Documents\\É",&c) && c.count==2);
    frame("explorer-accent-selection"); files_destroy(&app); fake_assert_clean();
    puts("PASS fx-explorer accented selection: scalar input, case pairs, repeat cycling, distinct accents, address completion, invalid scalars");
}
static void parity_views(void)
{
    fake_image_tree(); fake_create("/Documents/Sub",FM_DIR); fake_file("/Documents/large.txt",3100,1); fake_file("/Documents/small.bmp",7,1);
    start("/Documents"); activate(374); assert(du_dialog_id(&ui)==375);
    ui.dialog.items[5].value=0; ui.dialog.items[6].value=1; ui.dialog.items[7].value=1; ui.dialog.items[8].value=1;
    parity_dialog_frame("explorer-columns"); dialog_pick(0);
    assert(widget(LIST)->column_count==4 && app.column_keys[1]==2 && app.column_keys[2]==3 && app.column_keys[3]==4);
    activate(311); assert(widget(LIST)->column_count==3 && fm_folder_view(&app.navigation,app.model.path,0)->columns==13);
    activate(311); assert(widget(LIST)->column_count==4 && fm_folder_view(&app.navigation,app.model.path,0)->columns==29);
    int small=find("small.bmp"); assert(small>=0 && !strcmp(app.rows[small].text[1],app.texts[small].type));
    struct du_event sort={.type=DU_EV_SORT,.id=LIST,.index=1}; files_event(&ui,&sort,&app);
    assert(app.model.sort==2 && !app.model.descending); files_event(&ui,&sort,&app); assert(app.model.descending);
    widget(LIST)->columns[1].width=211;
    struct du_event resize={.type=DU_EV_CHANGE,.id=LIST,.index=1}; files_event(&ui,&resize,&app); settle();
    activate(372); assert(widget(LIST)->view==DU_SMALL);
    assert(!files_navigate(&app,"/Documents/Sub")); activate(18); assert(widget(LIST)->view==DU_ICONS);
    assert(!files_navigate(&app,"/Documents")); assert(widget(LIST)->view==DU_SMALL && app.model.sort==2 && app.model.descending);
    activate(20); assert(widget(LIST)->columns[1].width==211);
    frame("explorer-chosen-details"); settle();
    struct fm_navigation *loaded=calloc(1,sizeof(*loaded)); assert(loaded);
    assert(!fm_navigation_load(&fake_vfs,loaded));
    struct fm_folder_view *saved=fm_folder_view(loaded,"/Documents",0); assert(saved->columns==29 && saved->sort==2 && saved->descending);
    saved->columns=2; assert(fm_navigation_save(&fake_vfs,loaded)==-EINVAL); saved->columns=29;
    loaded->options=0x80000000u; assert(fm_navigation_save(&fake_vfs,loaded)==-EINVAL); loaded->options=0;
    int record=fake_lookup("/system/settings/files.navigation"); assert(record>=0);
    unsigned end=(unsigned)fake_nodes[record].meta.size; unsigned char old=fake_nodes[record].data[end-1];
    fake_nodes[record].data[end-1]=255; assert(fm_navigation_load(&fake_vfs,loaded)==-EINVAL); fake_nodes[record].data[end-1]=old;
    free(loaded); files_destroy(&app);
    start("/Documents"); assert(widget(LIST)->view==DU_DETAILS && app.model.sort==2 && app.model.descending && widget(LIST)->columns[1].width==211);
    assert(widget(LIST)->column_count==4 && app.column_keys[1]==2);
    assert(!files_navigate(&app,"/Documents/Sub")); assert(widget(LIST)->view==DU_ICONS);
    assert(!files_navigate(&app,"/Documents"));
    widget(LIST)->columns[0].width=600; resize.index=0; files_event(&ui,&resize,&app); settle();
    struct du_rect listbox=widget(LIST)->box;
    click(listbox.x+listbox.w-30,listbox.y+listbox.h-9); assert(widget(LIST)->hscroll>0);
    int type_x=listbox.x+2+600-widget(LIST)->hscroll+8;
    assert(type_x<listbox.x+listbox.w && du_header_hit(widget(LIST),type_x,listbox.y+8)==1);
    click(type_x,listbox.y+8); assert(app.model.sort==2 && !app.model.descending);
    frame("explorer-details-horizontal-scroll");
    files_destroy(&app); fake_assert_clean();
    puts("PASS fx-explorer views: chosen columns map cells/sort/resize, both directions, folder-specific view/sort/widths/columns survive navigation and reopen");
}
static void parity_options(void)
{
    fake_image_tree(); fake_create("/Documents/Sub",FM_DIR); start("/Documents");
    activate(OPTIONS); assert(ui.dialog.items[3].count==3);
    parity_dialog_frame("explorer-options-general"); parity_tab(1); parity_dialog_frame("explorer-options-view");
    parity_tab(2); parity_dialog_frame("explorer-options-types"); dialog_pick(1);
    assert(!app.navigation.options && app.navigation.style==0);
    activate(OPTIONS); ui.dialog.items[8].value=1; ui.dialog.items[15].value=1; ui.dialog.items[16].value=0;
    ui.dialog.items[12].value=0; ui.dialog.items[14].value=1; ui.dialog.items[17].value=1; dialog_pick(0); settle();
    assert((app.navigation.options&(FM_FULL_TITLE|FM_SINGLE_CLICK|FM_WEB_VIEW))==(FM_FULL_TITLE|FM_SINGLE_CLICK|FM_WEB_VIEW));
    assert((widget(LIST)->list_options&DU_LIST_SINGLE_CLICK) && !widget(150)->hidden);
    char title[256]; files_window_title(&app,title,sizeof(title)); assert(strstr(title,"Documents"));
    frame("explorer-web-information"); files_destroy(&app);
    start("/Documents/Sub"); assert(app.navigation.style==2 && (widget(LIST)->list_options&DU_LIST_SINGLE_CLICK));
    files_window_title(&app,title,sizeof(title)); assert(strstr(title,"Documents\\Sub"));
    activate(OPTIONS); ui.dialog.items[8].value=0; ui.dialog.items[15].value=0; ui.dialog.items[16].value=1; ui.dialog.items[17].value=0;
    dialog_pick(0); settle(); files_window_title(&app,title,sizeof(title)); assert(strstr(title,"Sub") && !strstr(title,"Documents"));
    activate(372); activate(OPTIONS); parity_tab(1);
    struct du_rect b=ui.dialog.items[10].box; click(b.x+10,b.y+10); dialog_pick(0); settle();
    assert(!files_navigate(&app,"/Documents")); assert(widget(LIST)->view==DU_SMALL);
    activate(OPTIONS); parity_tab(1); b=ui.dialog.items[11].box; click(b.x+10,b.y+10); dialog_pick(1); assert(widget(LIST)->view==DU_SMALL);
    activate(OPTIONS); parity_tab(1); b=ui.dialog.items[11].box; click(b.x+10,b.y+10); dialog_pick(0); settle();
    assert(widget(LIST)->view==DU_DETAILS && app.model.sort==0);
    activate(372); activate(OPTIONS); ui.dialog.items[9].value=0; dialog_pick(0); settle();
    assert(!files_navigate(&app,"/Documents/Sub")); activate(18); assert(!files_navigate(&app,"/Documents")); assert(widget(LIST)->view==DU_DETAILS);
    files_destroy(&app); fake_assert_clean();
    puts("PASS fx-explorer Folder Options: three tabs, cancel, persistent General/View, full/short titles, Web information, Like Current/Reset, remember off");
}
static void parity_roots(void)
{
    fake_image_tree(); fake_create("/Documents/Sub",FM_DIR); start("/Documents"); app.spawn=spawn;
    assert(app.tree[0].kind==FILES_NODE_DESKTOP && !strcmp(app.tree[0].name,"Desktop") && app.tree[1].kind==FILES_NODE_COMPUTER);
    const char *paths[]={"control:","printers:","network:",FM_RECYCLE};
    for (unsigned i=0;i<4;i++) assert(parity_node(paths[i])>=0);
    for (unsigned i=0;i<3;i++) {
        int row=parity_node(paths[i]); struct du_event e={.type=DU_EV_SELECT,.id=TREE,.index=row};
        files_event(&ui,&e,&app); settle();
        assert(!strcmp(spawned[0],i==0?"/Programs/control":i==1?"/Programs/printers":"/Programs/netshare"));
        assert(!strcmp(app.model.path,"/Documents"));
    }
    int row=parity_node("/Documents/Sub"); assert(row>=0);
    struct du_event context={.type=DU_EV_CONTEXT,.id=TREE,.index=row,.x=50,.y=190}; files_event(&ui,&context,&app);
    assert(item_index(app.popup,app.popup_count,843)>=0); frame("explorer-tree-context"); key(DU_KEY_ESC); activate(843);
    assert(app.model.clipboard_count==1 && !strcmp(app.model.clipboard[0],"/Documents/Sub"));
    row=parity_node("/Documents/Sub"); struct du_event open_tree={.type=DU_EV_SELECT,.id=TREE,.index=row};
    files_event(&ui,&open_tree,&app); settle(); assert(!strcmp(app.model.path,"/Documents/Sub"));
    fm_clipboard_clear(&app.model); du_focus(&ui,TREE); chord(DU_KEY_LCTRL,0x2e);
    assert(!strcmp(app.model.path,"/Documents/Sub") && app.model.clipboard_count==1 && !strcmp(app.model.clipboard[0],"/Documents/Sub"));
    key(DU_KEY_F2); assert(app.rename_index>=0 && !strcmp(widget(109)->text,"Sub"));
    du_set_text(widget(109),"Tree renamed"); key(DU_KEY_ENTER); settle(); assert(fake_lookup("/Documents/Tree renamed")>=0);
    row=parity_node(FM_RECYCLE); context.index=row; files_event(&ui,&context,&app);
    assert(item_index(app.popup,app.popup_count,842)<0 && item_index(app.popup,app.popup_count,845)<0); key(DU_KEY_ESC);
    assert(strstr(widget(108)->text,"My Computer"));
    files_destroy(&app); fake_assert_clean();
    puts("PASS fx-explorer shell roots: Desktop hierarchy, Computer, Control Panel/Printers/Network launch existing apps, Recycle Bin protected, captured tree clipboard target, zone");
}
static void parity_single_click(void)
{
    fake_image_tree(); fake_create("/Documents/Sub",FM_DIR); fake_file("/Documents/a.txt",1,1); start("/Documents");
    app.navigation.options|=FM_SINGLE_CLICK; files_update(&app);
    int row=find("Sub"); struct du_rect b=du_list_row(widget(LIST),(unsigned)row);
    motion(b.x+30,b.y+b.h/2); button(1); assert(!strcmp(app.model.path,"/Documents")); button(0);
    assert(!strcmp(app.model.path,"/Documents/Sub"));
    assert(!files_navigate(&app,"/Documents")); row=find("Sub"); b=du_list_row(widget(LIST),(unsigned)row);
    event(CIUKI_INPUT_KEY,DU_KEY_LCTRL,1,0); click(b.x+30,b.y+b.h/2); event(CIUKI_INPUT_KEY,DU_KEY_LCTRL,0,0);
    assert(!strcmp(app.model.path,"/Documents"));
    int other=find("a.txt"); b=du_list_row(widget(LIST),(unsigned)other); motion(b.x+30,b.y+b.h/2);
    struct du_event tick={.type=DU_EV_TICK,.id=3}; files_event(&ui,&tick,&app); ui.now+=600000000; files_event(&ui,&tick,&app);
    assert(app.model.entries[other].selected && !strcmp(app.model.path,"/Documents"));
    frame("explorer-single-click-selection"); files_destroy(&app); fake_assert_clean();
    puts("PASS fx-explorer single click: activation only on release, Ctrl selects without opening, timed point-to-select never navigates");
}
static void parity_hidden_rename(void)
{
    fake_image_tree(); fake_file("/Documents/known.txt",1,1); fake_file("/Documents/unknown.zzz",1,1); fake_file("/Documents/Link.lnk",1,1);
    start("/Documents"); app.model.hide_extensions=1; files_update(&app);
    int row=find("known.txt"); fm_select(&app.model,(unsigned)row,0); files_update(&app); activate(14);
    assert(!strcmp(widget(109)->text,"known")); du_set_text(widget(109),"renamed.part"); key(DU_KEY_ENTER); settle();
    assert(!du_dialog_id(&ui) && fake_lookup("/Documents/renamed.part.txt")>=0 && fake_lookup("/Documents/known.txt")<0);
    row=find("unknown.zzz"); fm_select(&app.model,(unsigned)row,0); files_update(&app); activate(14);
    assert(!strcmp(widget(109)->text,"unknown.zzz")); du_set_text(widget(109),"unknown.bin"); key(DU_KEY_ENTER);
    assert(du_dialog_id(&ui)==363); dialog_pick(1); key(DU_KEY_ESC);
    app.model.hide_extensions=0; files_update(&app); row=find("Link.lnk"); assert(!strcmp(app.rows[row].text[0],"Link"));
    fm_select(&app.model,(unsigned)row,0); files_update(&app); activate(14); assert(!strcmp(widget(109)->text,"Link"));
    du_set_text(widget(109),"Changed"); key(DU_KEY_ENTER); settle(); assert(fake_lookup("/Documents/Changed.lnk")>=0);
    frame("explorer-hidden-extension-rename"); files_destroy(&app); fake_assert_clean();
    puts("PASS fx-explorer hidden extensions: inline editor preserves known suffixes, displayed unknown changes warn, .lnk stays hidden");
}
static void parity_tests(void)
{ parity_unicode(); parity_views(); parity_options(); parity_roots(); parity_single_click(); parity_hidden_rename(); }

static void parity_layout_tests(void)
{
    const char *scheme=getenv("CIUKI_EXPLORER_SCHEME");
    if (scheme) {
        struct ciuki_settings cfg; cfg_defaults(&cfg); assert(!cfg_scheme_use(&cfg,scheme));
        assert(!desk_theme_use("Ciuki Blue")); if (cfg.appearance_set) desk_appearance_apply(&cfg.appearance);
    }
    const int sizes[][2]={{620,380},{680,440},{760,520}};
    for (unsigned size=0;size<3;size++) {
        fake_image_tree(); start("/Documents"); du_resize(&ui,pixels,sizes[size][0],sizes[size][1]); files_layout(&app);
        activate(OPTIONS);
        for (unsigned page=0;page<3;page++) {
            parity_tab(page); char name[80]; snprintf(name,sizeof(name),"explorer-layout-%dx%d-page-%u",sizes[size][0],sizes[size][1],page);
            parity_dialog_frame(name);
        }
        dialog_pick(1); activate(374); char name[80]; snprintf(name,sizeof(name),"explorer-layout-%dx%d-columns",sizes[size][0],sizes[size][1]);
        parity_dialog_frame(name); dialog_pick(1); files_destroy(&app); fake_assert_clean();
    }
    puts("PASS fx-explorer layout: cpui bounds/overlap/caption oracle, General/View/File Types/columns at three window sizes");
}
