/* SPDX-License-Identifier: MIT
 * fx-renameedit: Files' inline rename (the toolkit's label editor, du_list_label_edit) in Large Icons,
 * Thumbnails, Small Icons, List and Details, in Ciuki Blue and High Contrast Black: F2, typed text, the
 * box growing past the cell and shrinking back, Shift+Home, Esc, and a commit with Enter. frame() renders
 * the damage only and asserts that a full repaint gives the same pixels (no stale pixels). The checks are
 * the Windows 98 label edit: the item's label hidden under it, the name selected without its extension,
 * the box inside the list body, wrapped and centred on the icon in the icon views. */
static void rename_text(const char *s)
{
    for (size_t i=0;s[i];) {
        unsigned cp=(unsigned char)s[i], n=1;
        if (cp>=0xf0) { cp&=7; n=4; } else if (cp>=0xe0) { cp&=15; n=3; } else if (cp>=0xc0) { cp&=31; n=2; }
        for (unsigned k=1;k<n;k++) cp=cp<<6|((unsigned char)s[i+k]&63);
        i+=n; clock_ns+=10000000ull;
        struct ciuki_input_event e={.type=CIUKI_INPUT_TEXT,.source=2,.code=(int)cp,.monotonic_ns=clock_ns}; du_input(&ui,&e); settle();
    }
}
static void rename_box_checks(int index, const char *what)
{
    struct du_widget *list=widget(LIST), *edit=widget(109);
    struct du_rect b=edit->box, body=du_list_body(list);
    if (list->tick!=index+1 || edit->hidden) fprintf(stderr,"%s: tick %d, index %d, hidden %d\n",what,list->tick,index,edit->hidden);
    assert(list->tick==index+1 && !edit->hidden);   /* the label under the editor is not drawn */
    if (!(b.x>=body.x && b.y>=body.y && b.x+b.w<=body.x+body.w && b.y+b.h<=body.y+body.h))
        fprintf(stderr,"%s: editor %d,%d %dx%d outside the list body %d,%d %dx%d\n",what,b.x,b.y,b.w,b.h,body.x,body.y,body.w,body.h);
    assert(b.x>=body.x && b.y>=body.y && b.x+b.w<=body.x+body.w && b.y+b.h<=body.y+body.h);
    if (list->view==DU_ICONS || list->view==DU_THUMBS) {
        struct du_rect row=du_list_row(list,(unsigned)index); int cw=0,ch=0; assert(!du_list_cell(list,&cw,&ch));
        int centre=b.x+b.w/2, icon=row.x+cw/2;
        assert(edit->wrap==DU_EDIT_LABEL_WRAP && b.w<=cw+8);
        if (b.x>body.x && b.x+b.w<body.x+body.w && (centre<icon-2 || centre>icon+2)) fprintf(stderr,"%s: centre %d icon %d\n",what,centre,icon);
        assert(b.x==body.x || b.x+b.w==body.x+body.w || (centre>=icon-2 && centre<=icon+2));
    } else assert(edit->wrap==DU_EDIT_LABEL);
}
static void rename_view(const char *tag, int command)
{
    char name[96];
    #define RENAME_FRAME(step) do { snprintf(name,sizeof(name),"files-rename-%s-%s",tag,step); frame(name); } while (0)
    activate(command); settle();
    int k=find("Quarterly budget report for the Ciuki adoption fund 2026.txt"); assert(k>=0);
    fm_select(&app.model,(unsigned)k,0); files_update(&app); du_focus(&ui,LIST); key(DU_KEY_F2); settle();
    assert(app.rename_index==k);
    struct du_widget *edit=widget(109); size_t base=strlen("Quarterly budget report for the Ciuki adoption fund 2026");
    assert(edit->anchor==0 && edit->cursor==base);   /* the name without ".txt" */
    rename_box_checks(k,"begin"); RENAME_FRAME("01-begin");
    rename_text("Budget"); assert(!strcmp(edit->text,"Budget.txt")); rename_box_checks(k,"typed"); RENAME_FRAME("02-typed");
    int small=edit->box.w*edit->box.h;
    rename_text(" for the long winter of the Ciuki household and friends"); rename_box_checks(k,"grown");
    assert(edit->box.w*edit->box.h>small); RENAME_FRAME("03-grown");
    for (int i=0;i<40;i++) key(DU_KEY_BACKSPACE);
    rename_box_checks(k,"deleted"); RENAME_FRAME("04-deleted");
    event(CIUKI_INPUT_KEY,DU_KEY_LSHIFT,1,0); key(DU_KEY_HOME); event(CIUKI_INPUT_KEY,DU_KEY_LSHIFT,0,0);
    assert(edit->cursor!=edit->anchor); RENAME_FRAME("05-selection");
    key(DU_KEY_ESC); settle(); assert(app.rename_index<0 && !widget(LIST)->tick && edit->hidden); RENAME_FRAME("06-cancelled");
    /* A folder is selected whole; a commit renames and shows the label again. */
    k=find("Games"); fm_select(&app.model,(unsigned)k,0); files_update(&app); du_focus(&ui,LIST); key(DU_KEY_F2); settle();
    assert(edit->anchor==0 && edit->cursor==strlen("Games")); rename_box_checks(k,"folder"); key(DU_KEY_ESC); settle();
    k=find("a.txt"); fm_select(&app.model,(unsigned)k,0); files_update(&app); du_focus(&ui,LIST); key(DU_KEY_F2); settle();
    assert(edit->anchor==0 && edit->cursor==1); rename_text("Città di Ciùki"); rename_box_checks(k,"accents"); RENAME_FRAME("07-accents");
    key(DU_KEY_ENTER); settle(); assert(app.rename_index<0 && !widget(LIST)->tick && fake_lookup("/Documents/Città di Ciùki.txt")>=0);
    RENAME_FRAME("08-committed");
    assert(!fake_vfs.rename(fake_vfs.ctx,"/Documents/Città di Ciùki.txt","/Documents/a.txt"));
    activate(25); settle();
    #undef RENAME_FRAME
}
/* Round 2: the folder tree edits a folder's name in place, as Windows 98 Explorer (TVS_EDITLABELS): F2 on the
 * selected folder, a slow second click on its name (after the double-click time; a double click does not edit),
 * and Rename on another folder's context menu. The edited row's label is hidden, the whole name is selected,
 * the box starts one pixel left of the label and stays inside the tree; Enter renames the folder on disk and
 * the open folder follows it; Esc leaves it. */
static int tree_row(const char *name)
{ for (unsigned i=0;i<app.tree_count;i++) if (!strcmp(app.tree[i].name,name)) return (int)i; return -1; }
static void tree_box_checks(int row, const char *what)
{
    struct du_widget *tree=widget(TREE), *edit=widget(109);
    struct du_rect b=edit->box, body=du_list_body(tree), label=du_list_label(tree,(unsigned)row);
    if (tree->tick!=row+1 || edit->hidden || !app.rename_tree) fprintf(stderr,"%s: tick %d row %d hidden %d\n",what,tree->tick,row,edit->hidden);
    assert(app.rename_tree && app.rename_index==row && tree->tick==row+1 && !edit->hidden && edit->wrap==DU_EDIT_LABEL);
    assert(!widget(LIST)->tick);
    if (!(b.x>=body.x && b.y>=body.y && b.x+b.w<=body.x+body.w && b.y+b.h<=body.y+body.h))
        fprintf(stderr,"%s: editor %d,%d %dx%d outside the tree %d,%d %dx%d\n",what,b.x,b.y,b.w,b.h,body.x,body.y,body.w,body.h);
    assert(b.x>=body.x && b.y>=body.y && b.x+b.w<=body.x+body.w && b.y+b.h<=body.y+body.h);
    assert(b.x==label.x-1 && b.y<=label.y && b.y+b.h>=label.y+label.h);
}
static void slow_click(struct du_rect label)
{
    click(label.x+label.w/2,label.y+label.h/2); settle();
    clock_ns+=(uint64_t)ui.input_double_ms*1000000ull+1000000ull; du_tick(&ui,clock_ns); settle();
}
static void rename_tree(const char *tag)
{
    char name[96];
    #define TREE_FRAME(step) do { snprintf(name,sizeof(name),"files-rename-%s-tree-%s",tag,step); frame(name); } while (0)
    struct du_widget *tree=widget(TREE), *edit=widget(109);
    fake_create("/Documents/Old letters",FM_DIR); activate(REFRESH); settle();   /* after the list views: their frames keep their pins */
    int row=tree_row("Games"); assert(row>=0);
    struct du_rect label=du_list_label(tree,(unsigned)row);
    click(label.x+label.w/2,label.y+label.h/2); settle();   /* a first click selects and opens the folder */
    assert(!strcmp(app.model.path,"/Documents/Games") && app.rename_index<0);
    clock_ns+=2000000000ull; du_tick(&ui,clock_ns); settle(); assert(app.rename_index<0);   /* no edit without a second click */
    key(DU_KEY_F2); settle(); row=tree_row("Games");
    assert(edit->anchor==0 && edit->cursor==strlen("Games"));   /* a folder: the whole name */
    tree_box_checks(row,"tree begin"); TREE_FRAME("01-begin");
    rename_text("Giochi e passatempi della domenica"); tree_box_checks(row,"tree typed"); TREE_FRAME("02-typed");
    for (int i=0;i<20;i++) key(DU_KEY_BACKSPACE);
    tree_box_checks(row,"tree deleted"); TREE_FRAME("03-deleted");
    rename_text(" sì"); key(DU_KEY_ENTER); settle();
    assert(app.rename_index<0 && !app.rename_tree && !tree->tick && edit->hidden);
    assert(fake_lookup("/Documents/Giochi e passa sì")>=0 && fake_lookup("/Documents/Games")<0);
    assert(!strcmp(app.model.path,"/Documents/Giochi e passa sì"));   /* the open folder follows its new name */
    row=tree_row("Giochi e passa sì"); assert(row>=0 && (unsigned)row==tree->active); TREE_FRAME("04-committed");
    /* A slow second click on the selected folder's name edits it; Esc leaves the name. */
    label=du_list_label(tree,(unsigned)row); slow_click(label);
    tree_box_checks(row,"tree slow click"); TREE_FRAME("05-slow-click");
    key(DU_KEY_ESC); settle(); assert(app.rename_index<0 && !tree->tick && fake_lookup("/Documents/Giochi e passa sì")>=0);
    assert(du_focused(&ui)==TREE); TREE_FRAME("06-cancelled");
    /* A double click toggles the folder and never edits it. */
    click(label.x+label.w/2,label.y+label.h/2); click(label.x+label.w/2,label.y+label.h/2); settle();
    clock_ns+=2000000000ull; du_tick(&ui,clock_ns); settle(); assert(app.rename_index<0 && !tree->tick);
    /* Rename on another folder's context menu edits that folder in the tree. */
    int other=tree_row("Old letters"); assert(other>=0 && (unsigned)other!=tree->active);
    struct du_rect r=du_list_label(tree,(unsigned)other);
    motion(r.x+r.w/2,r.y+r.h/2); event(CIUKI_INPUT_BUTTON,2,1,0); event(CIUKI_INPUT_BUTTON,2,0,0); settle();
    assert(ui.popup); key(DU_KEY_ESC); assert(!ui.popup);   /* the menu closes as its Rename item is chosen */
    activate(846 /* C_TREE_RENAME */); settle(); other=tree_row("Old letters");
    assert(!strcmp(app.rename_path,"/Documents/Old letters")); tree_box_checks(other,"tree context"); TREE_FRAME("07-context");
    rename_text("Letters"); key(DU_KEY_ENTER); settle();
    assert(fake_lookup("/Documents/Letters")>=0 && fake_lookup("/Documents/Old letters")<0 && app.rename_index<0);
    assert(!fake_vfs.rename(fake_vfs.ctx,"/Documents/Letters","/Documents/Old letters"));
    assert(!fake_vfs.rename(fake_vfs.ctx,"/Documents/Giochi e passa sì","/Documents/Games"));
    files_navigate(&app,"/Documents"); settle();
    #undef TREE_FRAME
}
static void renameedit_files_tests(void)
{
    static const struct { const char *tag, *theme; } looks[]={{"ciuki-blue","Ciuki Blue"},{"hc-black","High Contrast Black"}};
    for (unsigned t=0;t<2;t++) {
        assert(!desk_theme_use(looks[t].theme));
        fake_image_tree(); fake_create("/Documents/Games",FM_DIR);
        fake_file("/Documents/Quarterly budget report for the Ciuki adoption fund 2026.txt",5,1);
        fake_file("/Documents/a.txt",1,1); fake_file("/Documents/Supercalifragilisticexpialidocious.doc",3,1);
        start("/Documents");
        static const struct { const char *tag; int command; } views[]={{"icons",18},{"thumbnails",373},{"small",372},{"list",19},{"details",20}};
        for (unsigned v=0;v<5;v++) { char tag[64]; snprintf(tag,sizeof(tag),"%s-%s",looks[t].tag,views[v].tag); rename_view(tag,views[v].command); }
        rename_tree(looks[t].tag);
        files_destroy(&app); fake_assert_clean();
    }
    assert(!desk_theme_use("Ciuki Blue"));
    puts("PASS fx-renameedit Files: inline rename in Large Icons, Thumbnails, Small Icons, List and Details (label hidden, base name selected, box sized to the text, wrapped and centred in icon views, inside the list, no stale pixels); folder tree: F2, slow second click, context Rename, Enter renames and the open folder follows, Esc, a double click does not edit");
}
