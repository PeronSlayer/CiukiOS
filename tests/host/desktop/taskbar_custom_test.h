/* SPDX-License-Identifier: MIT — Windows 98 G20 behavioral regression cases. */
#include "../../../apps/desktop/customize_io.h"
static int g20_menu_index(const struct sh_menu *m,const char *label)
{ for (int k=0;k<m->count;k++) if (!strcmp(m->items[k].label,label)) return k;return -1; }
static int g20_menu_y(const struct sh_menu *m,int index)
{
    int y=m->box.y+3+(m->scroll_max ? 12 : 0)-m->scroll;
    for (int k=0;k<index;k++) y+=m->items[k].flags&SH_ITEM_SEPARATOR ? SH_SEPARATOR : m->row_h;
    return y+m->row_h/2;
}
static void g20_menu_click(const char *label)
{
    struct sh_menu *m=&d.sh.menus[d.sh.levels-1];int k=g20_menu_index(m,label);assert(k>=0);
    left(m->box.x+m->box.w/2,g20_menu_y(m,k));
}
static void g20_snapshot(void)
{
    d.sh.custom=calloc(1,sizeof(*d.sh.custom));assert(d.sh.custom);
    struct sh_folder_snapshot *s=d.sh.custom;s->native_seeded=1;s->folders_count=SH_ROOTS;
    strcpy(s->folders[SH_ROOT_START],SH_START_FOLDER);strcpy(s->folders[SH_ROOT_PROGRAMS],SH_PROGRAMS_FOLDER);
    strcpy(s->folders[SH_ROOT_QUICK],SH_QUICK_FOLDER);strcpy(s->folders[SH_ROOT_LINKS],SH_LINKS_FOLDER);strcpy(s->folders[SH_ROOT_DESKTOP],SH_DESKTOP_FOLDER);
    s->count=3;
    for (int k=0;k<3;k++) {
        s->entries[k].parent=SH_ROOT_START;s->entries[k].folder=-1;
        snprintf(s->entries[k].label,64,"Pin %d",k);
        snprintf(s->entries[k].path,CFG_PATH_MAX,SH_START_FOLDER "/Pin %d.lnk",k);
    }
}
__attribute__((noinline)) static void g20_storage(void)
{
    static char cwd[1024],dir[1200];char path[CFG_PATH_MAX],second[CFG_PATH_MAX];assert(getcwd(cwd,sizeof(cwd)));
    snprintf(dir,sizeof(dir),"%s/build/host/g20-storage-XXXXXX",cwd);assert(mkdtemp(dir));
    assert(!sh_shortcut_add(dir,"/Programs/ciuknote","Note","--example"));
    assert(sh_shortcut_add(dir,"/Programs/ciuknote","Note",NULL)==-EEXIST);
    assert(sh_shortcut_add(dir,"/Programs/ciuknote","../bad",NULL)==-EINVAL);
    assert(!sh_join(path,sizeof(path),dir,"Note.lnk"));
    struct desk_launch_record *r=malloc(sizeof(*r));assert(r);
    assert(!sh_shortcut_read(path,r) && !strcmp(r->target,"/Programs/ciuknote") && !strcmp(r->arguments,"--example"));
    assert(!sh_shortcut_add(dir,path,"Copy",NULL));
    assert(!sh_join(second,sizeof(second),dir,"Copy.lnk"));
    assert(!sh_shortcut_read(second,r) && !strcmp(r->arguments,"--example"));
    assert(!sh_shortcut_add(dir,"https://example.com/","Web",NULL));
    assert(!sh_join(second,sizeof(second),dir,"Web.lnk"));
    assert(!sh_shortcut_read(second,r) && !strcmp(r->target,"/Programs/netsurf") && !strcmp(r->arguments,"\"https://example.com/\""));
    static struct sh_edit_request edit;memset(&edit,0,sizeof(edit));
    /* Every shell edit keeps the accepted metadata, including folder-backed
     * toolbar actions and the source/destination of shortcut drops. */
    struct stat accepted; assert(!stat(path,&accepted));
    struct desk_file_item item={.meta=sh_stat_meta(&accepted),.known=1}; strcpy(item.path,path);
    item.meta.dev++;
    const int stale_ops[]={SH_EDIT_RENAME,SH_EDIT_DELETE,SH_EDIT_ORDER,SH_EDIT_TOOLBAR};
    for (unsigned i=0;i<sizeof(stale_ops)/sizeof(*stale_ops);i++) {
        memset(&edit,0,sizeof(edit)); edit.operation=stale_ops[i]; edit.item=item;
        strcpy(edit.path,path); strcpy(edit.name,"Refused"); assert(sh_edit_apply(&edit)==-ESTALE);
        assert(!access(path,F_OK));
    }
    memset(&edit,0,sizeof(edit)); edit.operation=SH_EDIT_ADD; edit.sources_count=1;
    strcpy(edit.destination,dir); strcpy(edit.sources[0],path); edit.source_items[0]=item;
    assert(sh_edit_apply(&edit)==-ESTALE);
    edit.source_items[0].meta.dev--; assert(!stat(dir,&accepted));
    strcpy(edit.destination_item.path,dir); edit.destination_item.meta=sh_stat_meta(&accepted); edit.destination_item.known=1;
    edit.destination_item.meta.dev++; assert(sh_edit_apply(&edit)==-ESTALE);
    memset(&edit,0,sizeof(edit));
    puts("PASS captured shell edits: Rename/Delete/Order/Toolbar and shortcut-drop source/destination refuse changed devices");
    edit.operation=SH_EDIT_RENAME;strcpy(edit.path,path);strcpy(edit.name,"Renamed");assert(!sh_edit_apply(&edit));
    assert(!sh_join(path,sizeof(path),dir,"Renamed.lnk"));assert(!sh_shortcut_read(path,r));
    strcpy(edit.name,"Copy");assert(sh_edit_apply(&edit)==-EEXIST);strcpy(edit.name,"../escape");assert(sh_edit_apply(&edit)==-EINVAL);
    edit.operation=SH_EDIT_TOOLBAR;strcpy(edit.path,path);assert(sh_edit_apply(&edit)==-ENOTDIR);
    strcpy(edit.path,dir);assert(!sh_edit_apply(&edit));
    edit.operation=SH_EDIT_ORDER;strcpy(edit.path,dir);edit.count=3;
    strcpy(edit.order[0],"Web.lnk");strcpy(edit.order[1],"Renamed.lnk");strcpy(edit.order[2],"Copy.lnk");assert(!sh_edit_apply(&edit));
    struct sh_folder_snapshot *s=calloc(1,sizeof(*s));assert(s);s->folders_count=SH_ROOTS;strcpy(s->folders[SH_ROOT_QUICK],dir);
    sh_folder_scan(s,SH_ROOT_QUICK);assert(s->count==3 && !strcmp(s->entries[0].label,"Web") && !strcmp(s->entries[1].label,"Renamed"));
    struct ciuki_settings *cfg=calloc(1,sizeof(*cfg));assert(cfg);cfg_defaults(cfg);cfg_recent_add(cfg,"/Documents/older.txt");
    assert(!sh_join(path,sizeof(path),dir,"recent.lst"));
    FILE *f=fopen(path,"wb");assert(f);
    fputs("relative\n/Documents/new.txt\n/Documents/new.txt\n",f);
    for (unsigned k=0;k<20;k++) fprintf(f,"/Documents/%02u.txt\n",k);
    assert(!fclose(f));assert(!sh_recent_merge(cfg,path) && cfg->recent_count==15 && !strcmp(cfg->recent[0],"/Documents/new.txt"));
    assert(!strcmp(cfg->recent[14],"/Documents/13.txt"));
    assert(!sh_recent_clear(path) && !sh_recent_clear(path));cfg->recent_count=0;assert(!sh_recent_merge(cfg,path) && !cfg->recent_count);
    cfg->taskbar_top=0;cfg->taskbar_autohide=cfg->start_small=1;cfg->taskbar_edge=CFG_BAR_RIGHT;cfg->taskbar_size=96;
    cfg->toolbar_address=cfg->toolbar_links=cfg->toolbar_desktop=1;strcpy(cfg->toolbar_folder[0],dir);
    char *text=malloc(CFG_TEXT_MAX);assert(text);size_t len=cfg_format(cfg,text,CFG_TEXT_MAX);assert(len);
    cfg_defaults(cfg);assert(!cfg_parse(cfg,text,len));assert(!cfg->taskbar_top && cfg->taskbar_autohide && cfg->start_small && cfg->taskbar_edge==CFG_BAR_RIGHT && cfg->taskbar_size==96 && !strcmp(cfg->toolbar_folder[0],dir));
    const char *bad="taskbar_edge=4\ntaskbar_size=31\ntaskbar_autohide=maybe\n";assert(cfg_parse(cfg,bad,strlen(bad))==3);
    assert(!sh_join(path,sizeof(path),dir,"Example.url"));
    assert(!sh_write_atomic(path,"[InternetShortcut]\nURL=https://example.com/\n",sizeof("[InternetShortcut]\nURL=https://example.com/\n")-1));
    char url[256];assert(!sh_url_read(path,url,sizeof(url)) && !strcmp(url,"https://example.com/"));
    free(text);free(cfg);free(r);free(s);
    assert(!sh_menu_remove(dir,0));
    puts("PASS G20 storage: shortcuts preserve arguments, duplicate refusal, URL targets, rename, persisted order, shared 15 documents/clear, preference round trip");
}
static void g20_dock(void)
{
    setup();int w=window_new(211,"ciuknote");
    /* Each edge is reached with a real press/motion/release, then resized from its inner border. */
    const int points[4][2]={{W/2,DESK_TOPBAR+1},{1,H/2},{W-1,H/2},{W/2,H-1}};
    const int expected[4]={CFG_BAR_TOP,CFG_BAR_LEFT,CFG_BAR_RIGHT,CFG_BAR_BOTTOM};
    for (unsigned k=0;k<4;k++) {
        struct desk_box b=desk_taskbar(&d);int x=b.x+b.w-10,y=b.y+b.h-10;
        if (d.sh.cfg.taskbar_edge>=CFG_BAR_LEFT) { x=b.x+b.w/2;y=b.y+b.h-10; }
        point(x,y);event(CIUKI_INPUT_BUTTON,1,1,0);assert(d.sh.bar_drag && !d.sh.bar_resize);
        point(points[k][0],points[k][1]);assert(d.sh.cfg.taskbar_edge==expected[k]);event(CIUKI_INPUT_BUTTON,1,0,0);
        assert(!d.sh.bar_drag && d.sh.want_save);frame_matches("G20 taskbar dragged to edge");
        b=desk_taskbar(&d);int edge=d.sh.cfg.taskbar_edge;
        x=edge==CFG_BAR_LEFT ? b.x+b.w-1 : edge==CFG_BAR_RIGHT ? b.x : W-8;
        y=edge==CFG_BAR_TOP ? b.y+b.h-1 : edge==CFG_BAR_BOTTOM ? b.y : H-50;
        point(x,y);event(CIUKI_INPUT_BUTTON,1,1,0);assert(d.sh.bar_resize);
        int size=d.sh.cfg.taskbar_size;
        point(x+(edge==CFG_BAR_LEFT ? 20 : edge==CFG_BAR_RIGHT ? -20 : 0),y+(edge==CFG_BAR_TOP ? 20 : edge==CFG_BAR_BOTTOM ? -20 : 0));
        event(CIUKI_INPUT_BUTTON,1,0,0);assert(d.sh.cfg.taskbar_size>size);frame_matches("G20 taskbar border resize");
        desk_zoom(&d,w);assert(d.clients[w].zoomed);struct desk_box area=desk_work_area(&d);assert(d.clients[w].frame.x==area.x && d.clients[w].frame.y==area.y);desk_zoom(&d,w);
    }
    d.sh.cfg.taskbar_autohide=1;desk_shell_geometry(&d);point(W/2,H/2);d.now_ns+=1000000000ull;desk_shell_tick(&d);d.now_ns+=600000000ull;desk_shell_tick(&d);
    assert(d.sh.bar_hidden && desk_taskbar(&d).h==2);frame_matches("G20 auto hide");
    point(W-1,H-1);assert(!d.sh.bar_hidden && desk_taskbar(&d).h>2);frame_matches("G20 edge reveal");
    d.sh.cfg.taskbar_autohide=0;d.sh.cfg.taskbar_top=0;desk_shell_geometry(&d);desk_zoom(&d,w);
    assert(desk_work_area(&d).h==H-DESK_TOPBAR);frame_matches("G20 Always on Top unchecked");
    d.sh.cfg.taskbar_top=1;desk_shell_geometry(&d);assert(desk_hit(&d,W-2,H-2)<0);frame_matches("G20 Always on Top restored");
    clean();
}
static void g20_start(void)
{
    setup();g20_snapshot();desk_menu_open(&d,SH_MENU_START,0,0);
    assert(!strcmp(d.sh.menus[0].items[0].label,"Pin 0") && d.sh.menus[0].icon==32);
    frame_matches("G20 folder backed Start pins");
    struct sh_menu *m=&d.sh.menus[0];int x=m->box.x+60,y=g20_menu_y(m,0),dest=g20_menu_y(m,2);
    point(x,y);event(CIUKI_INPUT_BUTTON,1,1,0);point(x,dest);event(CIUKI_INPUT_BUTTON,1,0,0);
    assert(d.sh.edit.operation==SH_EDIT_ORDER && !strcmp(d.sh.edit.order[2],"Pin 0.lnk"));assert(!strcmp(d.sh.custom->entries[2].label,"Pin 0"));frame_matches("G20 Start drag reordering");
    d.sh.edit.operation=0;desk_menu_open(&d,SH_MENU_START,0,0);m=&d.sh.menus[0];right(m->box.x+60,g20_menu_y(m,0));
    assert(d.sh.menus[d.sh.levels-1].kind==SH_MENU_START_ITEM && d.sh.menus[0].kind==SH_MENU_START);frame_matches("G20 Start right click");g20_menu_click("Delete");
    assert(d.sh.edit.operation==SH_EDIT_DELETE && !strcmp(d.sh.edit.path,SH_START_FOLDER "/Pin 1.lnk"));d.sh.edit.operation=0;
    desk_menu_open(&d,SH_MENU_START,0,0); m=&d.sh.menus[0];
    d.sh.custom->entries[0].meta=(struct fm_meta){.type=FM_FILE,.dev=17}; d.sh.custom->entries[0].meta_known=1;
    right(m->box.x+60,g20_menu_y(m,0)); g20_menu_click("Rename"); assert(d.sh.prompt_mode==3);
    d.sh.custom->entries[0].meta.dev=18;
    strcpy(d.sh.run_text,"Accepted"); d.sh.run_length=(unsigned)strlen(d.sh.run_text); tap(DU_KEY_ENTER);
    assert(d.sh.edit.operation==SH_EDIT_RENAME && d.sh.edit.item.known && d.sh.edit.item.meta.dev==17);
    d.sh.edit.operation=0;
    puts("PASS captured Start rename prompt: a refreshed shell snapshot cannot replace the accepted device");
    d.sh.cfg.start_small=1;desk_menu_open(&d,SH_MENU_START,0,0);assert(d.sh.menus[0].icon==16 && d.sh.menus[0].row_h==SH_SUB_ROW);frame_matches("G20 small Start icons");
    d.sh.custom->count=4;struct sh_folder_item *favorite=&d.sh.custom->entries[3];
    *favorite=(struct sh_folder_item){.parent=SH_ROOT_FAVORITES,.folder=-1};strcpy(favorite->label,"Web");strcpy(favorite->path,SH_FAVORITES_FOLDER "/Web.url");
    desk_menu_close(&d);desk_menu_open(&d,SH_MENU_START,0,0);g20_menu_click("Favorites");g20_menu_click("Web");assert(!strcmp(d.sh.custom_open,SH_FAVORITES_FOLDER "/Web.url"));d.sh.custom_open[0]=0;
    desk_menu_close(&d);desk_menu_open(&d,SH_MENU_SETTINGS,100,60);g20_menu_click("Folder Options");assert(!strcmp(launched,"files") && !strcmp(launched_arg,"--folder-options"));
    /* The same drag gesture reorders Programs' folder-backed entries. */
    for (unsigned k=0;k<d.sh.custom->count;k++) d.sh.custom->entries[k].parent=SH_ROOT_PROGRAMS;
    desk_menu_open(&d,SH_MENU_PROGRAMS,100,60);m=&d.sh.menus[0];x=m->box.x+60;y=g20_menu_y(m,0);dest=g20_menu_y(m,2);
    point(x,y);event(CIUKI_INPUT_BUTTON,1,1,0);point(x,dest);event(CIUKI_INPUT_BUTTON,1,0,0);
    assert(d.sh.edit.operation==SH_EDIT_ORDER && !strcmp(d.sh.edit.path,SH_PROGRAMS_FOLDER));
    frame_matches("G20 Programs reorder");
    free(d.sh.custom);d.sh.custom=NULL;clean();
}
static void g20_toolbars(void)
{
    setup();g20_snapshot();
    struct sh_folder_snapshot *s=d.sh.custom;
    for (unsigned k=0;k<s->count;k++) s->entries[k].parent=SH_ROOT_QUICK;
    d.sh.cfg.toolbar_address=1;d.sh.cfg.toolbar_links=1;d.sh.cfg.toolbar_desktop=1;
    strcpy(d.sh.cfg.toolbar_folder[0],"/Documents/Tools");strcpy(s->folders[SH_ROOT_CUSTOM],"/Documents/Tools");
    desk_shell_geometry(&d);struct desk_toolbar_slot slots[DESK_TOOLBAR_SLOTS];int n=desk_toolbar_slots(&d,slots);assert(n>=6);
    int address=0,links=0,desktop=0,custom=0,quick=0;
    for (int k=0;k<n;k++) {
        address+=slots[k].kind==DESK_TOOLBAR_ADDRESS;
        links+=slots[k].kind==DESK_TOOLBAR_FOLDER && slots[k].arg==SH_ROOT_LINKS;
        desktop+=slots[k].kind==DESK_TOOLBAR_FOLDER && slots[k].arg==SH_ROOT_DESKTOP;
        custom+=slots[k].kind==DESK_TOOLBAR_FOLDER && slots[k].arg==SH_ROOT_CUSTOM;
        if (slots[k].kind==DESK_TOOLBAR_ITEM) {
            quick++;left(slots[k].box.x+5,slots[k].box.y+5);assert(!strcmp(d.sh.custom_open,s->entries[slots[k].arg].path));d.sh.custom_open[0]=0;
        }
    }
    assert(address && links && desktop && custom && quick==3);frame_matches("G20 all toolbars visible");
    for (int k=0;k<n;k++) if (slots[k].kind==DESK_TOOLBAR_ADDRESS) {
        left(slots[k].box.x+5,slots[k].box.y+5);assert(d.sh.address_focus);tap(0x1e);tap(0x30);tap(0x2e);tap(DU_KEY_BACKSPACE);tap(DU_KEY_ENTER);
        assert(!d.sh.address_focus && !strcmp(d.sh.custom_open,"ab"));d.sh.custom_open[0]=0;frame_matches("G20 inline Address input");
    }
    for (int k=0;k<n;k++) if (slots[k].kind==DESK_TOOLBAR_FOLDER) { left(slots[k].box.x+5,slots[k].box.y+5);assert(d.sh.levels);frame_matches("G20 folder toolbar menu");desk_menu_close(&d); }
    for (int k=0;k<n;k++) if (slots[k].kind==DESK_TOOLBAR_FOLDER && slots[k].arg==SH_ROOT_LINKS) {
        right(slots[k].box.x+5,slots[k].box.y+5);assert(d.sh.menus[0].kind==SH_MENU_TOOLBAR_CONTEXT);g20_menu_click("Close");assert(!d.sh.cfg.toolbar_links);frame_matches("G20 toolbar Close context command");break;
    }
    for (unsigned k=1;k<CFG_TOOLBARS;k++) snprintf(d.sh.cfg.toolbar_folder[k],CFG_PATH_MAX,"/Documents/Tools%u",k);
    desk_shell_geometry(&d);n=desk_toolbar_slots(&d,slots);int overflow=0;
    for (int k=0;k<n;k++) if (slots[k].kind==DESK_TOOLBAR_OVERFLOW) { overflow=1;left(slots[k].box.x+5,slots[k].box.y+5);assert(d.sh.menus[0].kind==SH_MENU_TOOLBAR_ALL);frame_matches("G20 toolbar overflow exposes all enabled folders");desk_menu_close(&d); }
    assert(overflow);for (unsigned k=1;k<CFG_TOOLBARS;k++) d.sh.cfg.toolbar_folder[k][0]=0;desk_shell_geometry(&d);
    /* New Toolbar accepts a folder, with validation deferred to the I/O worker. */
    desk_menu_open(&d,SH_MENU_TOOLBARS,200,100);g20_menu_click("New Toolbar...");assert(d.sh.prompt_mode==2);
    strcpy(d.sh.run_text,"/Documents/Tools");d.sh.run_length=(unsigned)strlen(d.sh.run_text);tap(DU_KEY_ENTER);
    assert(d.sh.edit.operation==SH_EDIT_TOOLBAR && !strcmp(d.sh.edit.path,"/Documents/Tools"));d.sh.edit.operation=0;
    /* External drags create shortcuts, preserving the source. */
    struct sh_dnd *g=&d.sh.dnd;
    g->source_allowed=FM_EFFECTS;
    g->active=1;g->button=1;g->source=-1;g->count=1;g->paths=calloc(1,sizeof(char *));g->paths[0]=strdup("/Documents/source.txt");g->types=malloc(1);g->types[0]='F'; g->items=calloc(1,sizeof(*g->items)); assert(g->items && !desk_folder_capture_path(&d,g->paths[0],g->items));
    struct desk_box q=desk_quick_launch_button(&d);point(q.x+5,q.y+5);assert(g->kind==SH_DROP_QUICK && g->effect==FM_EFFECT_LINK);
    event(CIUKI_INPUT_BUTTON,1,0,0);assert(d.sh.edit.operation==SH_EDIT_ADD && d.sh.edit.sources_count==1 && !strcmp(d.sh.edit.destination,SH_QUICK_FOLDER));frame_matches("G20 drop shortcut into Quick Launch");
    d.sh.edit.operation=0;g->source_allowed=FM_EFFECTS;g->active=1;g->button=1;g->source=-1;g->count=1;g->paths=calloc(1,sizeof(char *));g->paths[0]=strdup("/Documents/source.txt");g->types=malloc(1);g->types[0]='F'; g->items=calloc(1,sizeof(*g->items)); assert(g->items && !desk_folder_capture_path(&d,g->paths[0],g->items));
    struct desk_box b=desk_start_button(&d);point(b.x+b.w/2,b.y+b.h/2);assert(g->kind==SH_DROP_START);
    d.now_ns+=600000000ull;desk_shell_tick(&d);assert(d.menu_open && d.sh.menus[0].kind==SH_MENU_START);frame_matches("G20 hover opens Start during an external drag");
    struct sh_menu *menu=&d.sh.menus[0];point(menu->box.x+60,g20_menu_y(menu,g20_menu_index(menu,"Programs")));
    assert(d.sh.levels==2 && !strcmp(g->destination,SH_PROGRAMS_FOLDER));event(CIUKI_INPUT_BUTTON,1,0,0);
    assert(d.sh.edit.operation==SH_EDIT_ADD && !strcmp(d.sh.edit.destination,SH_PROGRAMS_FOLDER) && !d.menu_open);frame_matches("G20 drop shortcut into Programs");
    d.sh.edit.operation=0;g->source_allowed=FM_EFFECTS;g->active=1;g->button=1;g->source=-1;g->count=1;g->paths=calloc(1,sizeof(char *));g->paths[0]=strdup("/Documents/Tools");g->types=malloc(1);g->types[0]='D'; g->items=calloc(1,sizeof(*g->items)); assert(g->items && !desk_folder_capture_path(&d,g->paths[0],g->items));
    point(W-5,H-10);assert(g->kind==SH_DROP_TOOLBAR);event(CIUKI_INPUT_BUTTON,1,0,0);assert(d.sh.edit.operation==SH_EDIT_TOOLBAR);frame_matches("G20 folder drag creates a toolbar");
    free(d.sh.custom);d.sh.custom=NULL;clean();
}
/* fx-acc4 (acc-quake3 game-start, b5a0666e): VISE created its group in the
 * session's own Start Menu\Programs (CSIDL_PROGRAMS); the seeded Programs
 * menu listed only All Users, so Start > Programs > Q > Enter launched
 * Accessories > Calculator. The snapshot now scans the user's Programs as
 * its own root and the Programs menu merges it by name. */
__attribute__((noinline)) static void g20_user_programs(void)
{
    static char cwd[1024],dir[1200],group[1300];assert(getcwd(cwd,sizeof(cwd)));
    snprintf(dir,sizeof(dir),"%s/build/host/g20-user-XXXXXX",cwd);assert(mkdtemp(dir));
    snprintf(group,sizeof(group),"%s/Quake 3 Arena Demo",dir);assert(!sh_mkdirs(group));
    assert(!sh_shortcut_add(group,"C:\\Q3Ademo\\quake3.exe","quake3",NULL));
    struct ciuki_settings *cfg=calloc(1,sizeof(*cfg));assert(cfg);cfg_defaults(cfg);
    struct sh_folder_snapshot *s=calloc(1,sizeof(*s));assert(s);
    sh_snapshot_load_user(s,cfg,dir);
    assert(!strcmp(s->folders[SH_ROOT_USER_PROGRAMS],dir));
    int folder=-1,item=-1;
    for (unsigned k=0;k<s->count;k++) {
        if (s->entries[k].parent==SH_ROOT_USER_PROGRAMS && !strcmp(s->entries[k].label,"Quake 3 Arena Demo")) folder=s->entries[k].folder;
        if (folder>=0 && s->entries[k].parent==folder && !strcmp(s->entries[k].label,"quake3")) item=(int)k;
    }
    assert(folder>=SH_ROOTS && item>=0);
    sh_snapshot_load_user(s,cfg,SH_PROGRAMS_FOLDER);assert(!s->folders[SH_ROOT_USER_PROGRAMS][0]);   /* never twice */
    sh_snapshot_load_user(s,cfg,"relative/Programs");assert(!s->folders[SH_ROOT_USER_PROGRAMS][0]);
    sh_snapshot_load(s,cfg);assert(!s->folders[SH_ROOT_USER_PROGRAMS][0]);
    free(s);free(cfg);assert(!sh_menu_remove(dir,0));
    /* The menu: All Users order kept, the user's entries merged by name. */
    setup();g20_snapshot();s=d.sh.custom;
    strcpy(s->folders[SH_ROOT_USER_PROGRAMS],"/Windows/Profiles/u000003e8/Start Menu/Programs");
    static const char *const labels[]={"Accessories","Games","Quake 3 Arena Demo","Zeta","quake3"};
    const int parents[]={SH_ROOT_PROGRAMS,SH_ROOT_PROGRAMS,SH_ROOT_USER_PROGRAMS,SH_ROOT_USER_PROGRAMS,SH_ROOTS};
    s->count=5;s->folders_count=SH_ROOTS+1;
    snprintf(s->folders[SH_ROOTS],CFG_PATH_MAX,"%s/Quake 3 Arena Demo",s->folders[SH_ROOT_USER_PROGRAMS]);
    for (unsigned k=0;k<5;k++) {
        s->entries[k]=(struct sh_folder_item){.parent=parents[k],.folder=k==2 ? SH_ROOTS : -1};
        snprintf(s->entries[k].label,64,"%s",labels[k]);
        snprintf(s->entries[k].path,CFG_PATH_MAX,"%s/%s%s",k<2 ? SH_PROGRAMS_FOLDER : k==4 ? s->folders[SH_ROOTS] :
                 s->folders[SH_ROOT_USER_PROGRAMS],labels[k],k==2 ? "" : ".lnk");
    }
    desk_menu_open(&d,SH_MENU_PROGRAMS,100,60);
    struct sh_menu *m=&d.sh.menus[0];
    /* fx-iconaudit: a merged group goes before the shortcuts (Windows 98 order); here the
     * All Users entries are shortcuts, so the user's Quake group leads. */
    assert(g20_menu_index(m,"Quake 3 Arena Demo")==0 && g20_menu_index(m,"Accessories")==1 &&
           g20_menu_index(m,"Games")==2 && g20_menu_index(m,"Zeta")==3 && m->count==4);
    assert(m->items[0].action==SH_ACT_SUBMENU);
    g20_menu_click("Quake 3 Arena Demo");g20_menu_click("quake3");
    assert(!strcmp(d.sh.custom_open,s->entries[4].path));d.sh.custom_open[0]=0;
    desk_menu_close(&d);free(d.sh.custom);d.sh.custom=NULL;clean();
    puts("PASS fx-acc4 seeded Programs menu merges the session's own Start Menu\\Programs");
}
static void g20_merged_programs(void)
{
    setup();g20_snapshot();struct sh_folder_snapshot *s=d.sh.custom;
    strcpy(s->folders[SH_ROOT_USER_PROGRAMS],"/Personal/Programs");
    const char *labels[]={"Games","gAMES","Tools","tOOLS","Common","Personal","Same","sAME"};
    const int folders[]={SH_ROOTS,SH_ROOTS+1,SH_ROOTS+2,SH_ROOTS+3,-1,-1,-1,-1};
    const int parents[]={SH_ROOT_PROGRAMS,SH_ROOT_USER_PROGRAMS,SH_ROOTS,SH_ROOTS+1,SH_ROOTS+2,SH_ROOTS+3,SH_ROOTS+2,SH_ROOTS+3};
    s->count=8;s->folders_count=SH_ROOTS+4;
    for(unsigned k=0;k<8;k++) {
        struct sh_folder_item *e=s->entries+k;
        *e=(struct sh_folder_item){.folder=folders[k],.parent=parents[k]};
        snprintf(e->label,64,"%s",labels[k]);snprintf(e->path,CFG_PATH_MAX,"/fixture/%u.lnk",k);
    }
    desk_menu_open(&d,SH_MENU_PROGRAMS,100,60);
    assert(d.sh.menus[0].count==1);g20_menu_click("Games");
    assert(d.sh.menus[1].count==1);g20_menu_click("Tools");
    struct sh_menu *m=d.sh.menus+2;
    assert(m->count==3&&g20_menu_index(m,"Common")>=0&&g20_menu_index(m,"Personal")>=0);
    assert(g20_menu_index(m,"Same")==-1&&g20_menu_index(m,"sAME")>=0);
    g20_menu_click("sAME");assert(!strcmp(d.sh.custom_open,"/fixture/7.lnk"));
    desk_menu_close(&d);
    /* Overflow across both roots opens both physical folders. fx-iconaudit: only beyond the
     * scrolling menu's capacity (SH_MENU_FOLDER_ITEMS); an ordinary folder never shows it. */
    s->count=SH_MENU_FOLDER_ITEMS+4;s->folders_count=SH_ROOTS;
    for(unsigned k=0;k<s->count;k++) {
        s->entries[k]=(struct sh_folder_item){.folder=-1,.parent=k%2 ? SH_ROOT_PROGRAMS : SH_ROOT_USER_PROGRAMS};
        snprintf(s->entries[k].label,64,"Entry %02u",k);
        snprintf(s->entries[k].path,CFG_PATH_MAX,"/fixture/%u.lnk",k);
    }
    desk_menu_open(&d,SH_MENU_PROGRAMS,100,60);m=d.sh.menus;
    assert(m->count==SH_MENU_FOLDER_ITEMS+1&&g20_menu_index(m,"More... Open Folder")>=0&&m->scroll_max>0);
    /* The overflow row is the last one of the scrolled menu: End reaches it, Enter opens it. */
    unsigned before=launch_count;desk_shell_key(&d,DU_KEY_END,1);desk_shell_key(&d,DU_KEY_END,0);
    assert(m->hot==m->count-1);desk_shell_key(&d,DU_KEY_ENTER,1);desk_shell_key(&d,DU_KEY_ENTER,0);
    assert(launch_count==before+2);
    assert(!strcmp(last_launch_args[before%2],SH_PROGRAMS_FOLDER));
    assert(!strcmp(last_launch_args[(before+1)%2],"/Personal/Programs"));
    free(d.sh.custom);d.sh.custom=NULL;clean();
    puts("PASS merged Programs: case-insensitive groups and nested groups, personal shortcut wins, mixed-root overflow opens both folders");
}
static int fx_verify_pending;
static int fx_verify_hook(struct desktop *desktop) { (void)desktop; return fx_verify_pending; }
/* fx-verifyinput: the Start-menu keys arrive while the verifier makes the folder scan slow. Every key is
 * applied in order against the snapshot that lands, never against the stale menu. */
static void g20_type_ahead(void)
{
    setup();g20_snapshot();desk_snapshot_pending=fx_verify_hook;fx_verify_pending=1;
    key(DU_KEY_LCTRL,1);tap(DU_KEY_ESC);key(DU_KEY_LCTRL,0);
    assert(d.menu_open && d.sh.levels==1);
    tap(0x19);tap(DU_KEY_DOWN);tap(DU_KEY_DOWN);                 /* P, Down, Down */
    assert(d.sh.levels==1 && d.sh.snap_held==3 && d.sh.held_count==6);   /* waiting (presses and releases), none lost, none applied early */
    d.sh.custom->count=0;desk_shell_custom_updated(&d);          /* the new snapshot lands... */
    desk_shell_menu_keys_service(&d);
    assert(d.sh.held_count==6 && d.sh.levels==1);                /* ...but its publication is still pending */
    fx_verify_pending=0;desk_shell_menu_keys_service(&d);
    assert(!d.sh.held_count && d.sh.levels==2 && d.sh.menus[1].kind==SH_MENU_PROGRAMS);
    assert(!d.sh.snap_active && d.sh.snap_held==3 && d.sh.snap_replayed==3 && !d.sh.snap_capped);   /* the [desktop] menu snapshot record was written once */
    /* The same keys with nothing pending reach the same highlight. */
    int held_hot=d.sh.menus[1].hot;
    desk_menu_close(&d);desk_menu_open(&d,SH_MENU_START,0,0);
    tap(0x19);tap(DU_KEY_DOWN);tap(DU_KEY_DOWN);
    assert(d.sh.levels==2 && held_hot>=0 && d.sh.menus[1].hot==held_hot);
    /* A bounded wait: a snapshot that never lands does not swallow the keys. */
    desk_menu_close(&d);fx_verify_pending=1;desk_menu_open(&d,SH_MENU_START,0,0);
    tap(0x19);assert(d.sh.held_count==2 && d.sh.levels==1);
    d.now_ns+=11000000000ull;desk_shell_menu_keys_service(&d);
    assert(!d.sh.held_count && d.sh.levels==2);
    assert(!d.sh.snap_active && d.sh.snap_held==1 && d.sh.snap_replayed==1 && d.sh.snap_capped==1);
    desk_snapshot_pending=NULL;free(d.sh.custom);d.sh.custom=NULL;clean();
    puts("PASS fx-verifyinput: Start-menu type-ahead waits for the folder snapshot and replays in order");
}
/* fx-menuhold: Programs > Games > Trial, as the DOS calibration harness types it. */
static void fx_menuhold_snapshot(void)
{
    g20_snapshot();struct sh_folder_snapshot *s=d.sh.custom;
    strcpy(s->folders[SH_ROOTS],SH_PROGRAMS_FOLDER "/Games");s->folders_count=SH_ROOTS+1;
    struct sh_folder_item *e=&s->entries[s->count++];
    e->parent=SH_ROOT_PROGRAMS;e->folder=SH_ROOTS;strcpy(e->label,"Games");snprintf(e->path,CFG_PATH_MAX,"%s",SH_PROGRAMS_FOLDER "/Games");
    e=&s->entries[s->count++];
    e->parent=SH_ROOTS;e->folder=-1;strcpy(e->label,"Trial Hocus");snprintf(e->path,CFG_PATH_MAX,"%s",SH_PROGRAMS_FOLDER "/Games/Trial Hocus.lnk");
}
static void fx_ctrl_esc(void) { key(DU_KEY_LCTRL,1);tap(DU_KEY_ESC);key(DU_KEY_LCTRL,0); }
/* The real predicate's rule (customize_runtime.inc custom_snapshot_pending): the open menu waits for a
 * scan of its own generation or newer. */
static int fx_menuhold_gen_hook(struct desktop *desktop)
{ return desktop->sh.menu_gen && (int)(desktop->sh.custom_gen_have-desktop->sh.menu_gen)<0; }
/* fx-menuhold (beta-img10 759ddcbe and five more, img9 079d7832, 1c42b8ae, b0443178): the harness types
 * menu-refresh "Ctrl+Esc, P, (5 s), Esc, Esc" and then launch "Ctrl+Esc, P, G, Enter, T, Enter" while the
 * Start-menu snapshot is still pending. Before the fix P, Esc, Esc were held, Ctrl+Esc overtook them and
 * closed the menu, the two Esc were dropped (levels==0), and P, G, Enter, T, Enter reached the desktop icons:
 * Enter opened the Pictures icon twice ([desktop] menu snapshot held=3 replayed=1, two Files windows). */
static void fx_menuhold(void)
{
    setup();fx_menuhold_snapshot();d.sh.cfg.desktop_icons=1;d.pictures_exists=1;d.sh.icon_count=0;desk_shell_apply(&d);
    desk_snapshot_pending=fx_verify_hook;fx_verify_pending=1;
    unsigned launches=launch_count;launched[0]=0;
    fx_ctrl_esc();assert(d.menu_open && d.sh.levels==1);
    tap(0x19);d.now_ns+=5000000000ull;desk_shell_menu_keys_service(&d);                   /* P, sleep 5 */
    tap(DU_KEY_ESC);d.now_ns+=270000000ull;tap(DU_KEY_ESC);d.now_ns+=270000000ull;       /* Esc, Esc */
    fx_ctrl_esc();tap(0x19);tap(0x22);tap(DU_KEY_ENTER);tap(0x14);tap(DU_KEY_ENTER);     /* Ctrl+Esc, P, G, Enter, T, Enter */
    desk_shell_menu_keys_service(&d);
    /* Ctrl+Esc waits behind the keys typed before it; nothing reached the desktop. */
    assert(d.sh.levels==1 && d.sh.menus[0].kind==SH_MENU_START && d.sh.snap_held==10);
    assert(!d.sh.custom_open[0] && launch_count==launches && !launched[0]);
    fx_verify_pending=0;desk_shell_menu_keys_service(&d);                                 /* the snapshot lands */
    assert(!d.sh.held_count && !d.sh.levels && !d.menu_open);
    assert(!strcmp(d.sh.custom_open,SH_PROGRAMS_FOLDER "/Games/Trial Hocus.lnk"));      /* Programs > Games > Trial */
    assert(launch_count==launches && !launched[0]);                                      /* no desktop icon opened */
    /* The second open's record: the five launch keys, all replayed into it. */
    assert(!d.sh.snap_active && d.sh.snap_held==5 && d.sh.snap_replayed==5 && !d.sh.snap_passed && !d.sh.snap_capped);
    d.sh.custom_open[0]=0;
    desk_snapshot_pending=NULL;fx_verify_pending=0;free(d.sh.custom);d.sh.custom=NULL;clean();
    /* The exact beta-img10 signature (held=3 replayed=1): the first scan lands after P, P opens Programs and
     * the Programs refresh is pending again while Esc, Esc and the launch keys arrive. Before the fix:
     * Ctrl+Esc closed the menu, Esc, Esc were dropped and Enter opened the Pictures icon twice. */
    for (int gen=0;gen<2;gen++) {
        setup();fx_menuhold_snapshot();d.sh.cfg.desktop_icons=1;d.pictures_exists=1;d.sh.icon_count=0;desk_shell_apply(&d);
        desk_snapshot_pending=gen ? fx_menuhold_gen_hook : fx_verify_hook;fx_verify_pending=1;
        unsigned before=launch_count;launched[0]=0;
        fx_ctrl_esc();tap(0x19);assert(d.sh.held_count==2);
        fx_verify_pending=0;d.sh.custom_gen_have=d.sh.custom_gen_want;desk_shell_menu_keys_service(&d);   /* the scan lands: P opens Programs */
        assert(d.sh.levels==2 && d.sh.menus[1].kind==SH_MENU_PROGRAMS && d.sh.custom_refresh);
        fx_verify_pending=!gen;                     /* fx-verifyinput's predicate: the Programs refresh is pending again */
        tap(DU_KEY_ESC);tap(DU_KEY_ESC);desk_shell_menu_keys_service(&d);
        assert(gen ? !d.sh.levels && !d.sh.held_count : d.sh.levels==2 && d.sh.held_count==4);   /* generation rule: applied at once */
        fx_ctrl_esc();desk_shell_menu_keys_service(&d);
        tap(0x19);tap(0x22);tap(DU_KEY_ENTER);tap(0x14);tap(DU_KEY_ENTER);desk_shell_menu_keys_service(&d);
        assert(d.sh.levels && !d.sh.custom_open[0] && launch_count==before);              /* still waiting, nothing elsewhere */
        fx_verify_pending=0;d.sh.custom_gen_have=d.sh.custom_gen_want;desk_shell_menu_keys_service(&d);
        assert(!d.sh.levels && !d.sh.held_count && launch_count==before && !launched[0]);
        assert(!strcmp(d.sh.custom_open,SH_PROGRAMS_FOLDER "/Games/Trial Hocus.lnk"));
        desk_snapshot_pending=NULL;fx_verify_pending=0;free(d.sh.custom);d.sh.custom=NULL;clean();
    }
    /* A key that closes the menu passes the following keys to the new focus, exactly as if typed after it:
     * Ctrl+Esc, Esc (the Start button keeps the focus), P, Down, Enter give the same result held or not. */
    struct fx_outcome { int levels, kind, hot, taskbar, focus; unsigned launches; char launched[64]; } typed[2];
    for (int held=0;held<2;held++) {
        setup();fx_menuhold_snapshot();d.sh.cfg.desktop_icons=1;d.pictures_exists=1;d.sh.icon_count=0;desk_shell_apply(&d);
        desk_snapshot_pending=fx_verify_hook;fx_verify_pending=held;launched[0]=0;unsigned before=launch_count;
        fx_ctrl_esc();tap(DU_KEY_ESC);tap(0x19);tap(DU_KEY_DOWN);tap(DU_KEY_ENTER);
        if (held) { assert(d.sh.levels==1 && d.sh.snap_held==4);fx_verify_pending=0;desk_shell_menu_keys_service(&d);assert(!d.sh.held_count); }
        typed[held]=(struct fx_outcome){d.sh.levels,d.sh.levels ? d.sh.menus[0].kind : -1,d.sh.levels ? d.sh.menus[d.sh.levels-1].hot : -2,
                                        d.sh.taskbar_key,d.focus,launch_count-before,""};
        snprintf(typed[held].launched,sizeof(typed[held].launched),"%s",launched);
        desk_snapshot_pending=NULL;fx_verify_pending=0;free(d.sh.custom);d.sh.custom=NULL;clean();
    }
    assert(!memcmp(&typed[0],&typed[1],sizeof(typed[0])));
    setup();fx_menuhold_snapshot();
    /* fx-menuhold: Programs asks for a refresh of its own (f2-95); keys typed into it do not wait for that
     * second scan, and a scan older than the open does not end the wait. */
    desk_snapshot_pending=fx_menuhold_gen_hook;
    fx_ctrl_esc();assert(d.sh.levels==1 && d.sh.menu_gen && d.sh.menu_gen==d.sh.custom_gen_want);
    tap(0x19);assert(d.sh.held_count==2 && d.sh.levels==1);
    d.sh.custom_gen_have=d.sh.custom_gen_want-1;desk_shell_menu_keys_service(&d);
    assert(d.sh.held_count==2 && d.sh.levels==1);                                        /* a scan from before the open */
    d.sh.custom_gen_have=d.sh.custom_gen_want;desk_shell_menu_keys_service(&d);
    assert(!d.sh.held_count && d.sh.levels==2 && d.sh.menus[1].kind==SH_MENU_PROGRAMS && d.sh.custom_refresh);
    tap(DU_KEY_ESC);assert(d.sh.levels==1 && !d.sh.held_count);                          /* applied at once */
    tap(DU_KEY_ESC);assert(!d.sh.levels);
    /* A full queue or a cut input stream delivers everything, in order; nothing is dropped. */
    desk_snapshot_pending=fx_verify_hook;fx_verify_pending=1;
    fx_ctrl_esc();for (int k=0;k<101;k++) tap(DU_KEY_DOWN);
    assert(d.sh.snap_capped && d.sh.levels==1);
    fx_verify_pending=0;desk_shell_menu_keys_service(&d);assert(!d.sh.held_count);
    int held_hot=d.sh.menus[0].hot;
    desk_menu_close(&d);fx_ctrl_esc();for (int k=0;k<101;k++) tap(DU_KEY_DOWN);
    assert(d.sh.menus[0].hot==held_hot);
    desk_menu_close(&d);fx_verify_pending=1;fx_ctrl_esc();tap(0x19);assert(d.sh.held_count==2 && d.sh.levels==1);
    event(CIUKI_INPUT_RESYNC,0,0,0);
    assert(!d.sh.held_count && d.sh.levels==2 && d.sh.menus[1].kind==SH_MENU_PROGRAMS && d.sh.snap_capped);
    desk_snapshot_pending=NULL;fx_verify_pending=0;free(d.sh.custom);d.sh.custom=NULL;clean();
    puts("PASS fx-menuhold: held keys replay in order through the whole input path; Ctrl+Esc waits its turn and keys after a closing key reach the new focus");
}
static void g20_all(void) { g20_storage();g20_dock();g20_start();g20_type_ahead();fx_menuhold();g20_toolbars();g20_user_programs();g20_merged_programs();puts("PASS G20 taskbar and Start menu customization"); }
