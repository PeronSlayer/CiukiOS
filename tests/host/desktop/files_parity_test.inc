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
    int small=find("small.bmp"); assert(small>=0 && !strcmp(app.rows[small].text[1],files_row_type(&app,small)));
    struct du_event sort={.type=DU_EV_SORT,.id=LIST,.index=1}; files_event(&ui,&sort,&app);
    assert(app.model.sort==2 && !app.model.descending); files_event(&ui,&sort,&app); assert(app.model.descending);
    widget(LIST)->columns[1].width=211;
    struct du_event resize={.type=DU_EV_CHANGE,.id=LIST,.index=1}; files_event(&ui,&resize,&app); settle();
    activate(372); assert(widget(LIST)->view==DU_SMALL);
    assert(!files_navigate(&app,"/Documents/Sub")); activate(18); assert(widget(LIST)->view==DU_ICONS);
    assert(!files_navigate(&app,"/Documents")); assert(widget(LIST)->view==DU_SMALL && app.model.sort==2 && app.model.descending);
    activate(20); assert(widget(LIST)->columns[1].width==211);
    frame("explorer-chosen-details"); settle();
    files_destroy(&app);   /* fx-explorerperf: the window's views are written when the window ends, not at each change */
    struct fm_navigation *loaded=calloc(1,sizeof(*loaded)); assert(loaded);
    assert(!fm_navigation_load(&fake_vfs,loaded));
    struct fm_folder_view *saved=fm_folder_view(loaded,"/Documents",0); assert(saved->columns==29 && saved->sort==2 && saved->descending);
    saved->columns=2; assert(fm_navigation_save(&fake_vfs,loaded)==-EINVAL); saved->columns=29;
    loaded->options=0x80000000u; assert(fm_navigation_save(&fake_vfs,loaded)==-EINVAL); loaded->options=0;
    int record=fake_lookup("/system/settings/files.navigation"); assert(record>=0);
    unsigned end=(unsigned)fake_nodes[record].meta.size; unsigned char old=fake_nodes[record].data[end-1];
    fake_nodes[record].data[end-1]=255; assert(fm_navigation_load(&fake_vfs,loaded)==-EINVAL); fake_nodes[record].data[end-1]=old;
    free(loaded);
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
static int parity_network_view(struct files_app *a, struct ns_browser *v)
{
    (void)a; memset(v,0,sizeof(*v)); strcpy(v->selected,"WORKGROUP");
    strcpy(v->peers[0].name,"ALPHA"); strcpy(v->peers[0].comment,"Game server"); strcpy(v->peers[0].group,"WORKGROUP");
    strcpy(v->peers[1].name,"BETA"); strcpy(v->peers[1].group,"WORKGROUP");
    strcpy(v->peers[2].name,"GAMMA"); strcpy(v->peers[2].group,"OFFICE");
    strcpy(v->groups[0].name,"OFFICE"); strcpy(v->groups[1].name,"WORKGROUP");
    return 0;
}
static void parity_tree_select(const char *path)
{
    int row=parity_node(path); assert(row>=0);
    struct du_event e={.type=DU_EV_SELECT,.id=TREE,.index=row}; files_event(&ui,&e,&app); settle();
    assert(!strcmp(app.model.path,path));
}
static void parity_roots(void)
{
    fake_image_tree(); fake_create("/Documents/Sub",FM_DIR); fake_file("/Documents/Desktop/notes.txt",4,1); start("/Documents"); app.spawn=spawn;
    assert(app.tree[0].kind==FILES_NODE_DESKTOP && !strcmp(app.tree[0].name,"Desktop") && app.tree[1].kind==FILES_NODE_COMPUTER);
    const char *paths[]={FM_CONTROL,FM_PRINTERS,FM_NETWORK,FM_RECYCLE};
    for (unsigned i=0;i<4;i++) assert(parity_node(paths[i])>=0);
    assert(parity_node(FM_PRINTERS)<parity_node(FM_CONTROL) && parity_node(FM_CONTROL)<parity_node(FM_NETWORK));
    /* Control Panel is a folder of the shared applet catalogue; an applet opens its page. */
    parity_tree_select(FM_CONTROL); assert(!spawned[0][0] && app.model.count>=10);
    int display=find("Display"); assert(display>=0 && fm_entry_shell(&app.model,(unsigned)display));
    assert(!strcmp(widget(ADDRESS)->text,"Control Panel"));
    char path[FM_PATH]; assert(fm_entry_path(&app.model,(unsigned)display,path)==-EPERM);
    fm_select(&app.model,(unsigned)display,0); files_update(&app);
    assert(widget(CUT)->disabled && widget(COPY)->disabled && widget(PASTE)->disabled);
    struct du_event open={.type=DU_EV_OPEN,.id=LIST,.index=display}; files_event(&ui,&open,&app); settle();
    assert(!strcmp(spawned[0],"/Programs/control") && !strcmp(spawned[1],"--panel=display"));
    int printers=find("Printers"); assert(printers>=0);
    unsigned printer_rows=0;for(unsigned k=0;k<app.model.count;k++)printer_rows+=!strcmp(app.model.entries[k].name,"Printers");
    assert(printer_rows==1); /* Shared catalog and shell junction expose one destination. */
    const struct fm_shell_item *printer_item=fm_entry_shell(&app.model,(unsigned)printers);
    assert(printer_item && !strcmp(printer_item->target,FM_PRINTERS));
    open.index=printers; files_event(&ui,&open,&app); settle();
    assert(!strcmp(app.model.path,FM_PRINTERS));
    /* Printers: Add Printer first, then the spooler's printers (its default when unconfigured). */
    assert(app.model.count==2 && !strcmp(app.model.entries[0].name,"Add Printer") && !strcmp(fm_entry_shell(&app.model,1)->name,"Generic / Text Only"));
    open.index=1; files_event(&ui,&open,&app); settle(); assert(!strcmp(spawned[0],"/Programs/printers") && !strcmp(spawned[1],"--queue=0"));
    fm_select(&app.model,1,0); files_update(&app);du_focus(&ui,LIST);chord(DU_KEY_LALT,DU_KEY_ENTER);
    assert(!strcmp(spawned[0],"/Programs/printers") && !strcmp(spawned[1],"--printer=0:Generic / Text Only") && !strcmp(spawned[2],"--properties"));
    open.index=0; files_event(&ui,&open,&app); settle(); assert(!strcmp(spawned[1],"--add"));
    activate(3); assert(!app.model.path[0]);
    /* Network Neighborhood: Entire Network, this workgroup's computers, their shares. */
    app.network_view=parity_network_view;
    fake_create("//ALPHA",FM_DIR); fake_create("//ALPHA/Games",FM_DIR); fake_create("//ALPHA/ADMIN$",FM_DIR); fake_file("//ALPHA/LASER",1,1);
    parity_tree_select(FM_NETWORK); assert(!strcmp(widget(ADDRESS)->text,"Network Neighborhood"));
    assert(app.model.count==3 && !strcmp(app.model.entries[0].name,"Entire Network") && !strcmp(app.model.entries[1].name,"ALPHA") &&
           !strcmp(app.model.entries[2].name,"BETA") && !strcmp(files_row_type(&app,1),"Game server"));
    assert(parity_node("//ALPHA")>=0 && parity_node(FM_ENTIRE_NETWORK)>=0 && parity_node("//GAMMA")<0);
    open.index=1; files_event(&ui,&open,&app); settle(); assert(!strcmp(app.model.path,"//ALPHA"));
    assert(app.model.count==2 && find("ADMIN$")<0 && find("Games")>=0 && find("LASER")>=0);
    assert(parity_node("//ALPHA/Games")>=0 && app.tree[parity_node("//ALPHA/Games")].kind==FILES_NODE_FOLDER);
    open.index=find("LASER"); files_event(&ui,&open,&app); settle(); assert(!strcmp(spawned[0],"/Programs/printers") && !strcmp(spawned[1],"--add") && !strcmp(spawned[2],"--network=//ALPHA/LASER"));
    open.index=find("Games"); files_event(&ui,&open,&app); settle(); assert(!strcmp(app.model.path,"//ALPHA/Games"));
    frame("explorer-network-share");
    activate(3); assert(!strcmp(app.model.path,"//ALPHA")); activate(3); assert(!strcmp(app.model.path,FM_NETWORK));
    open.index=0; files_event(&ui,&open,&app); settle(); assert(!strcmp(app.model.path,FM_ENTIRE_NETWORK) && find("OFFICE")>=0 && find("WORKGROUP")>=0);
    open.index=find("OFFICE"); files_event(&ui,&open,&app); settle(); assert(app.model.count==1 && !strcmp(app.model.entries[0].name,"GAMMA"));
    activate(3); assert(!strcmp(app.model.path,FM_ENTIRE_NETWORK)); activate(3); assert(!strcmp(app.model.path,FM_NETWORK));
    struct du_event sel={.type=DU_EV_SELECT,.id=ADDRESS}; du_set_text(widget(ADDRESS),"\\\\ALPHA"); files_event(&ui,&sel,&app); settle();
    assert(!strcmp(app.model.path,"//ALPHA"));
    /* Desktop: My Computer, My Documents, Network Neighborhood and the Recycle Bin precede its files. */
    activate(3); activate(3); assert(!strcmp(app.model.path,"/Documents/Desktop") && widget(3)->disabled);
    assert(app.model.count==5 && !strcmp(app.model.entries[0].name,"My Computer") && !strcmp(app.model.entries[1].name,"My Documents") &&
           !strcmp(app.model.entries[2].name,"Network Neighborhood") && !strcmp(app.model.entries[3].name,"Recycle Bin") && !strcmp(app.model.entries[4].name,"notes.txt"));
    fm_select(&app.model,0,0); files_update(&app); assert(widget(7)->disabled && widget(CUT)->disabled);
    du_focus(&ui,LIST);chord(DU_KEY_LALT,DU_KEY_ENTER);
    assert(!strcmp(spawned[0],"/Programs/control") && !strcmp(spawned[1],"--panel=system"));
    fm_select(&app.model,2,0);files_update(&app);chord(DU_KEY_LALT,DU_KEY_ENTER);
    assert(!strcmp(spawned[1],"--panel=network"));
    fm_select(&app.model,0,0);files_update(&app);
    open.index=0; files_event(&ui,&open,&app); settle(); assert(!app.model.path[0] && !widget(3)->disabled);
    activate(3); assert(!strcmp(app.model.path,"/Documents/Desktop"));
    frame("explorer-desktop-namespace");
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
    row=parity_node(FM_CONTROL); context.index=row; files_event(&ui,&context,&app);
    assert(item_index(app.popup,app.popup_count,842)<0 && item_index(app.popup,app.popup_count,844)<0); key(DU_KEY_ESC);
    assert(strstr(widget(108)->text,"My Computer"));
    files_destroy(&app); fake_assert_clean();
    puts("PASS fx-explorer shell namespace: Desktop items, Computer, Control Panel applets, Printers, Network Neighborhood computers/workgroups/shares, Up hierarchy, protected items, tree clipboard target, zone");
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
/* fx-explorer: hand-placed Large and Small Icons keep their places per
 * folder across navigation and a new window; Line Up snaps to the grid. */
static void parity_positions(void)
{
    fake_image_tree(); fake_create("/Documents/Sub",FM_DIR); fake_file("/Documents/a.txt",1,1); fake_file("/Documents/b.txt",1,1);
    start("/Documents"); activate(18); assert(widget(LIST)->view==DU_ICONS && fm_folder_view(&app.navigation,"/Documents",0)->auto_arrange);
    activate(361); assert(!fm_folder_view(&app.navigation,"/Documents",0)->auto_arrange && widget(LIST)->icon_positions);
    int k=find("b.txt"); app.model.entries[k].icon_x=300; app.model.entries[k].icon_y=140; activate(362); settle();
    k=find("b.txt"); assert(app.model.entries[k].icon_x==304 && app.model.entries[k].icon_y==136);
    activate(372); assert(widget(LIST)->view==DU_SMALL && widget(LIST)->icon_positions);
    int cw=0,ch=0; assert(!du_list_cell(widget(LIST),&cw,&ch) && ch==DU_ROW && cw>=90);
    k=find("a.txt"); app.model.entries[k].small_x=cw*2+5; app.model.entries[k].small_y=DU_ROW*3+2; activate(362); settle();
    k=find("a.txt"); assert(app.model.entries[k].small_x==cw*2 && app.model.entries[k].small_y==DU_ROW*3);
    struct du_rect cell=du_list_row(widget(LIST),(unsigned)k), body=du_list_body(widget(LIST));
    assert(cell.x==body.x+cw*2 && cell.y==body.y+DU_ROW*3);
    assert(du_list_hit(widget(LIST),cell.x+8,cell.y+8)==k);
    frame("explorer-small-icons-positions");
    assert(!files_navigate(&app,"/Documents/Sub")); assert(!files_navigate(&app,"/Documents"));
    k=find("a.txt"); assert(app.model.entries[k].small_placed && app.model.entries[k].small_x==cw*2 && app.model.entries[k].small_y==DU_ROW*3);
    k=find("b.txt"); assert(app.model.entries[k].icon_placed && app.model.entries[k].icon_x==304);
    files_destroy(&app);
    start("/Documents"); assert(widget(LIST)->view==DU_SMALL);
    k=find("a.txt"); assert(app.model.entries[k].small_x==cw*2 && app.model.entries[k].small_y==DU_ROW*3);
    activate(18); k=find("b.txt"); assert(app.model.entries[k].icon_x==304 && app.model.entries[k].icon_y==136 && widget(LIST)->icon_positions[k].x==304);
    /* Remember each folder's view settings off: a move is not kept. */
    activate(OPTIONS); parity_tab(1); ui.dialog.items[9].value=0; dialog_pick(0); settle();
    k=find("b.txt"); app.model.entries[k].icon_x=0; app.model.entries[k].icon_y=272; activate(362); settle();
    files_destroy(&app); start("/Documents"); activate(18);
    k=find("b.txt"); assert(app.model.entries[k].icon_y!=272);
    files_destroy(&app); fake_assert_clean();
    puts("PASS fx-explorer icon positions: free Large/Small Icons, Line Up grid, kept per folder across navigation and reopen, not kept with remember off");
}
static int parity_set_attributes(const char *path, uint32_t bits)
{
    int n=fake_lookup(path); if (n<0) return -ENOENT;
    fake_nodes[n].meta.attributes=(fake_nodes[n].meta.attributes&CIUKI_ATTR_DIRECTORY)|bits; return 0;
}
static int parity_text(const char *path, const char *needle)
{
    int n=fake_lookup(path); if (n<0) return 0;
    char text[4096]; unsigned size=(unsigned)fake_nodes[n].meta.size<sizeof(text)-1 ? (unsigned)fake_nodes[n].meta.size : (unsigned)sizeof(text)-1;
    memcpy(text,fake_nodes[n].data,size); text[size]=0; return strstr(text,needle)!=NULL;
}
/* fx-explorer: Customize this Folder: background picture, caption colour
 * and folder icon in desktop.ini, other lines kept, removal. */
static void parity_customize(void)
{
    fake_image_tree(); fake_create("/Documents/Pics",FM_DIR); fake_file("/Documents/Pics/a.txt",1,1);
    int bmp=fake_file("/Documents/Pics/tile.bmp",70,0);
    static const unsigned char header[54]={'B','M',70,0,0,0,0,0,0,0,54,0,0,0,40,0,0,0,2,0,0,0,2,0,0,0,1,0,24,0,0,0,0,0,16,0,0,0,0x13,0x0b,0,0,0x13,0x0b,0,0,0,0,0,0,0,0,0,0};
    memcpy(fake_nodes[bmp].data,header,54);
    static const unsigned char pixels_bgr[16]={0,0,255, 0,255,0, 0,0, 255,0,0, 255,255,255, 0,0};
    memcpy(fake_nodes[bmp].data+54,pixels_bgr,16);
    static const char kept[]="[.ShellClassInfo]\r\nInfoTip=Kept\r\n";
    int ini=fake_file("/Documents/Pics/desktop.ini",(unsigned)strlen(kept),0); memcpy(fake_nodes[ini].data,kept,strlen(kept));
    start("/Documents/Pics"); app.set_attributes=parity_set_attributes; activate(18);
    assert(!widget(LIST)->data);
    activate(376); assert(du_dialog_id(&ui)==238 && !ui.dialog.items[3].text[0] && !strcmp(ui.dialog.items[7].text,"0"));
    parity_dialog_frame("explorer-customize-folder");
    du_set_text(&ui.dialog.items[5],"bad"); dialog_pick(0);
    /* fx-nestdlg: the error is a message box owned by Customize this Folder, which stays below it. */
    assert(ui.dialog.kind==DU_DLG_MESSAGE && du_dialog_depth(&ui)==1 && du_dialog_level(&ui,0)->id==238 && strstr(ui.dialog.text,"0x00BBGGRR"));
    dialog_pick(0); assert(du_dialog_id(&ui)==238 && !du_dialog_depth(&ui) && ui.dialog.focus==5);
    du_set_text(&ui.dialog.items[3],"tile.bmp"); du_set_text(&ui.dialog.items[5],"0x000000FF"); du_set_text(&ui.dialog.items[6],"C:\\Programs\\demo.ico");
    du_set_text(&ui.dialog.items[7],"2"); dialog_pick(0); settle(); assert(!du_dialog_id(&ui));
    assert(parity_text("/Documents/Pics/desktop.ini","IconArea_Image=tile.bmp") && parity_text("/Documents/Pics/desktop.ini","InfoTip=Kept"));
    assert(parity_text("/Documents/Pics/desktop.ini","IconFile=C:\\Programs\\demo.ico") && parity_text("/Documents/Pics/desktop.ini","IconIndex=2"));
    assert(fake_nodes[fake_lookup("/Documents/Pics/desktop.ini")].meta.attributes==(CIUKI_ATTR_HIDDEN|CIUKI_ATTR_SYSTEM));
    assert(fake_nodes[fake_lookup("/Documents/Pics")].meta.attributes&CIUKI_ATTR_READONLY);
    const struct du_list_background *bg=widget(LIST)->data;
    assert(bg && bg->width==2 && bg->height==2 && bg->pixels[0]==0x0000ffu && bg->pixels[1]==0xffffffu && bg->pixels[2]==0xff0000u && bg->pixels[3]==0x00ff00u && bg->text_set && bg->text==0xff0000u);
    frame("explorer-folder-background");
    assert(!files_navigate(&app,"/Documents")); assert(!widget(LIST)->data);
    int folder=find("Pics"); assert(folder>=0 && (app.model.entries[folder].meta.attributes&CIUKI_ATTR_READONLY));
    assert(!files_navigate(&app,"/Documents/Pics")); assert(widget(LIST)->data);
    activate(376); assert(!strcmp(ui.dialog.items[3].text,"tile.bmp") && !strcmp(ui.dialog.items[7].text,"2"));
    dialog_pick(2); settle();
    assert(!widget(LIST)->data && parity_text("/Documents/Pics/desktop.ini","InfoTip=Kept") && !parity_text("/Documents/Pics/desktop.ini","IconArea"));
    assert(!parity_text("/Documents/Pics/desktop.ini","ShellFolderViews") && !parity_text("/Documents/Pics/desktop.ini","IconFile"));
    assert(fake_nodes[fake_lookup("/Documents/Pics")].meta.attributes&CIUKI_ATTR_READONLY);   /* its InfoTip still needs the folder flag */
    assert(!fake_vfs.unlink(NULL,"/Documents/Pics/desktop.ini"));
    activate(376); du_set_text(&ui.dialog.items[3],"tile.bmp"); dialog_pick(0); settle(); assert(widget(LIST)->data);
    activate(376); dialog_pick(2); settle(); assert(fake_lookup("/Documents/Pics/desktop.ini")<0);
    assert(!(fake_nodes[fake_lookup("/Documents/Pics")].meta.attributes&CIUKI_ATTR_READONLY));
    files_destroy(&app); fake_assert_clean();
    puts("PASS fx-explorer folder customization: background picture tiled, caption colour, folder icon, desktop.ini lines kept, attributes, removal");
}
static void parity_tests(void)
{ parity_unicode(); parity_views(); parity_options(); parity_roots(); parity_single_click(); parity_hidden_rename(); parity_positions(); parity_customize(); }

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
