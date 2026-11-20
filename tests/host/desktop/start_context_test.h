/* SPDX-License-Identifier: MIT
 * deskicons: the Windows 98 context menu of a Start menu item. Included by taskbar_test.c (the production
 * shell with the G20 fixtures). References: Windows 98 Start menu items offer Open, Send To, Cut, Copy,
 * Create Shortcut, Delete, Rename, Properties; a folder Open, Explore, Sort by Name; the Start menu stays
 * open while the context menu is shown, and an item dragged to the desktop makes its shortcut there.
 * With DESKICONS_FRAMES=DIR the frames are written as DIR/<name>.xrgb for the lead to look at. */
static void sc_frame(const char *name)
{
    frame_matches(name);
    const char *dir=getenv("DESKICONS_FRAMES"); if (!dir) return;
    char path[1024]; snprintf(path,sizeof(path),"%s/%s.xrgb",dir,name);
    FILE *f=fopen(path,"wb"); assert(f && fwrite(d.pixels,4,(size_t)W*H,f)==(size_t)W*H && !fclose(f));
}
static const struct sh_menu *sc_top(void) { return &d.sh.menus[d.sh.levels-1]; }
/* The labels of the open context menu, separators as "-". */
static void sc_labels(char *out,size_t cap)
{
    out[0]=0; const struct sh_menu *m=sc_top();
    for (int k=0;k<m->count;k++) {
        size_t n=strlen(out); snprintf(out+n,cap-n,"%s%s",k ? "|" : "",m->items[k].flags&SH_ITEM_SEPARATOR ? "-" : m->items[k].label);
    }
}
static void sc_fixture(char *root,size_t cap)
{
    static char cwd[1024]; assert(getcwd(cwd,sizeof(cwd)));
    snprintf(root,cap,"%s/build/host/startctx-XXXXXX",cwd); assert(mkdtemp(root));
}
/* Start menu with two shortcut files and a folder "Tools" holding two items, on real files. */
static void sc_menu(const char *root)
{
    char start[CFG_PATH_MAX],tools[CFG_PATH_MAX],path[CFG_PATH_MAX];
    assert(!sh_join(start,sizeof(start),root,"Start Menu") && !sh_join(tools,sizeof(tools),start,"Tools"));
    assert(!sh_mkdirs(tools));
    assert(!sh_shortcut_add(start,"/Programs/ciuknote","Editor",NULL));
    assert(!sh_shortcut_add(start,"/Programs/files","Files",NULL));
    assert(!sh_shortcut_add(tools,"/Programs/tasks","Zeta",NULL));
    assert(!sh_shortcut_add(tools,"/Programs/help","alpha",NULL));
    d.sh.custom=calloc(1,sizeof(*d.sh.custom)); assert(d.sh.custom);
    struct sh_folder_snapshot *s=d.sh.custom; s->native_seeded=1; s->folders_count=SH_ROOTS+1;
    strcpy(s->folders[SH_ROOT_START],start);
    strcpy(s->folders[SH_ROOTS],tools);   /* a sub-folder after the roots, as the scan numbers them */
    const char *names[]={"Editor","Files"};
    for (int k=0;k<2;k++) {
        s->entries[k].parent=SH_ROOT_START; s->entries[k].folder=-1; snprintf(s->entries[k].label,64,"%s",names[k]);
        assert(!sh_join(path,sizeof(path),start,k ? "Files.lnk" : "Editor.lnk")); strcpy(s->entries[k].path,path);
    }
    s->entries[2].parent=SH_ROOT_START; s->entries[2].folder=SH_ROOTS; strcpy(s->entries[2].label,"Tools"); strcpy(s->entries[2].path,tools);
    const char *kids[]={"Zeta","alpha"};
    for (int k=0;k<2;k++) {
        struct sh_folder_item *e=&s->entries[3+k]; e->parent=SH_ROOTS; e->folder=-1; snprintf(e->label,64,"%s",kids[k]);
        char file[80]; snprintf(file,sizeof(file),"%s.lnk",kids[k]); assert(!sh_join(e->path,sizeof(e->path),tools,file));
    }
    s->count=5;
}
static int sc_row(int level,const char *label)
{
    const struct sh_menu *m=&d.sh.menus[level]; int k=g20_menu_index(m,label); assert(k>=0); return g20_menu_y(m,k);
}
static void sc_cases(void)
{
    char root[1024]; sc_fixture(root,sizeof(root));
    char text[512];

    /* 1. Right click on a Start item: its own menu, over the open Start menu. */
    setup(); sc_menu(root); desk_menu_open(&d,SH_MENU_START,0,0);
    struct sh_menu *m=&d.sh.menus[0];
    right(m->box.x+60,sc_row(0,"Editor"));
    assert(d.sh.levels==2 && d.sh.menus[0].kind==SH_MENU_START && d.sh.menus[1].kind==SH_MENU_START_ITEM && d.sh.menus[1].ctx);
    assert(d.menu_open);   /* the Start menu stays open */
    sc_labels(text,sizeof(text));
    assert(!strcmp(text,"Open|Send To|-|Cut|Copy|-|Create Shortcut|Delete|Rename|Find Target...|-|Properties") ||
           !strcmp(text,"Open|Send To|-|Cut|Copy|-|Create Shortcut|Delete|Rename|-|Properties"));
    sc_frame("start-item-context");
    /* Hovering the Start row below the context menu leaves it open. */
    point(m->box.x+8,sc_row(0,"Files")); assert(d.sh.levels==2);
    /* Send To opens beside it with the Desktop shortcut. */
    left(sc_top()->box.x+40,sc_row(1,"Send To"));
    assert(d.sh.levels==3 && d.sh.menus[2].kind==SH_MENU_START_SENDTO && d.sh.menus[2].ctx);
    sc_frame("start-item-sendto");
    left(d.sh.menus[2].box.x+40,sc_row(2,"Desktop (create shortcut)"));
    assert(!d.sh.levels && d.sh.edit.operation==SH_EDIT_ADD && !strcmp(d.sh.edit.destination,sh_desktop_folder()));
    assert(strstr(d.sh.edit.path,"Editor.lnk") && !strcmp(d.sh.edit.name,"Editor"));
    /* The worker's step, with the destination on the fixture: a real .lnk, then "Editor (2)". */
    struct sh_edit_request *edit=calloc(1,sizeof(*edit)); assert(edit); *edit=d.sh.edit; d.sh.edit.operation=0;
    char desktop[CFG_PATH_MAX],made[CFG_PATH_MAX]; assert(!sh_join(desktop,sizeof(desktop),root,"Desktop"));
    snprintf(edit->destination,sizeof(edit->destination),"%s",desktop); memset(&edit->destination_item,0,sizeof(edit->destination_item));
    assert(!sh_edit_apply(edit) && !sh_edit_apply(edit));
    assert(!sh_join(made,sizeof(made),desktop,"Editor.lnk"));
    struct desk_launch_record *r=malloc(sizeof(*r)); assert(r);
    assert(!sh_shortcut_read(made,r) && !strcmp(r->target,"/Programs/ciuknote"));
    assert(!sh_join(made,sizeof(made),desktop,"Editor (2).lnk") && !access(made,F_OK));
    free(r); free(edit);

    /* 2. Properties of the item, and Esc / outside clicks close only the context menu. */
    desk_menu_open(&d,SH_MENU_START,0,0); m=&d.sh.menus[0];
    right(m->box.x+60,sc_row(0,"Files")); assert(d.sh.levels==2);
    tap(DU_KEY_ESC); assert(d.sh.levels==1 && d.menu_open && d.sh.menus[0].kind==SH_MENU_START);
    right(m->box.x+60,sc_row(0,"Files")); assert(d.sh.levels==2);
    left(W-60,H-120); assert(d.sh.levels==1 && d.menu_open);   /* a click on the desktop: the Start menu stays */
    right(m->box.x+60,sc_row(0,"Files"));
    launched[0]=launched_arg[0]=0;
    left(sc_top()->box.x+40,sc_row(1,"Properties"));
    assert(!d.sh.levels && !strcmp(launched,"files") && !strncmp(launched_arg,"--properties=",13) &&
           !strncmp(launched_arg+13,d.sh.custom->entries[1].path,strlen(launched_arg+13)));   /* launched_arg keeps 96 bytes */

    /* 3. A folder: Open, Explore, Sort by Name; Sort orders its items by name and saves the order. */
    desk_menu_open(&d,SH_MENU_START,0,0); m=&d.sh.menus[0];
    right(m->box.x+60,sc_row(0,"Tools"));
    assert(d.sh.menus[d.sh.levels-1].kind==SH_MENU_START_FCTX && d.menu_open);
    sc_labels(text,sizeof(text));
    assert(!strncmp(text,"Open|Explore|Sort by Name|Send To|-|Cut|Copy|-|Create Shortcut|Delete|Rename",70));
    sc_frame("start-folder-context");
    assert(!strcmp(d.sh.custom->entries[3].label,"Zeta"));
    left(sc_top()->box.x+40,sc_row(d.sh.levels-1,"Sort by Name"));
    assert(!d.sh.levels && d.sh.edit.operation==SH_EDIT_ORDER && d.sh.edit.count==2);
    assert(!strcmp(d.sh.edit.order[0],"alpha.lnk") && !strcmp(d.sh.edit.order[1],"Zeta.lnk"));
    assert(!strcmp(d.sh.custom->entries[3].label,"alpha") && !strcmp(d.sh.custom->entries[4].label,"Zeta"));
    d.sh.edit.operation=0;

    /* 4. An item dragged from Start to the desktop makes its shortcut there. */
    desk_menu_open(&d,SH_MENU_START,0,0); m=&d.sh.menus[0];
    point(m->box.x+60,sc_row(0,"Files")); event(CIUKI_INPUT_BUTTON,CIUKI_BUTTON_LEFT,1,0);
    point(W/2,H/2); event(CIUKI_INPUT_BUTTON,CIUKI_BUTTON_LEFT,0,0);
    assert(!d.sh.levels && d.sh.edit.operation==SH_EDIT_ADD && !strcmp(d.sh.edit.destination,sh_desktop_folder()) &&
           strstr(d.sh.edit.path,"Files.lnk") && !strcmp(d.sh.edit.name,"Files"));
    d.sh.edit.operation=0;

    /* 5. Built-in programs get the same menu over Start (Programs > ciuknote). */
    free(d.sh.custom); d.sh.custom=NULL;
    desk_menu_open(&d,SH_MENU_PROGRAMS,10,60); m=&d.sh.menus[0]; int found=-1;
    for (int i=0;i<m->count;i++) if (m->items[i].action==SH_ACT_LAUNCH && !strcmp(d.programs[m->items[i].arg].name,"ciuknote")) found=i;
    assert(found>=0);
    right(m->box.x+60,g20_menu_y(m,found));
    assert(d.sh.levels==2 && d.sh.menus[1].kind==SH_MENU_BUILTIN_ITEM);
    left(sc_top()->box.x+40,sc_row(1,"Create Shortcut"));
    assert(!d.sh.levels && d.sh.edit.operation==SH_EDIT_ADD && !strcmp(d.sh.edit.path,"/Programs/ciuknote") &&
           !strcmp(d.sh.edit.destination,sh_desktop_folder()));
    d.sh.edit.operation=0;
    clean();
    puts("PASS deskicons: the Start menu item context menu over the open Start menu (item, folder, Send To, Properties, Sort by Name, drag to the desktop)");
}
