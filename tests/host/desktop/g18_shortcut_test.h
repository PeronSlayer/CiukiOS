/* SPDX-License-Identifier: MIT
 * Included by window_model_test.c; production shell paths, five presenters. */
#ifndef CIUKI_G18_SHORTCUT_TEST_H
#define CIUKI_G18_SHORTCUT_TEST_H
#include "../../../apps/desktop/builtin_link.h"
static unsigned g18_shortcut_saves,g18_hotkey_launches;
static struct desk_launch_record g18_saved_record;
static uint32_t g18_icon16[256],g18_icon32[1024];
static unsigned g18_snapshot_polls;
static char g18_find_folder[260];
static int g18_find_target_launch(struct desktop *desktop,const struct desk_program *program)
{
    assert(!strcmp(program->name,"files") && desktop->launch_arg);
    snprintf(g18_find_folder,sizeof(g18_find_folder),"%s",desktop->launch_arg); return 1234;
}
static int g18_pending_snapshot(struct desktop *desktop,struct desk_link_entry *out,unsigned cap)
{ (void)desktop; (void)out; (void)cap; g18_snapshot_polls++; return -EAGAIN; }
static const uint32_t *g18_icon_snapshot(struct desktop *desktop,const char *source,unsigned size)
{ (void)desktop; (void)source; return size==16 ? g18_icon16 : size==32 ? g18_icon32 : NULL; }
static int g18_save_shortcut(struct desktop *desktop,const struct desk_file_item *item,const struct desk_launch_record *record)
{
    (void)desktop;
    assert(!strcmp(item->path,"/Users/Test/Start Menu/Programs/Vendor/Tools/Editor.lnk"));
    g18_shortcut_saves++; g18_saved_record=*record; return 0;
}
static int g18_read_shortcut(struct desktop *desktop,const char *source,struct desk_launch_record *record)
{
    assert(!strcmp(source,desktop->v3_links[0].source));
    *record=desktop->v3_links[0].launch; return 0;
}
static int g18_launch_shortcut(struct desktop *desktop,const struct desk_launch_record *record)
{
    (void)desktop; assert(!strcmp(record->target,"C:\\Programs\\EDITOR.EXE"));
    g18_hotkey_launches++; return 0;
}
static int g18_menu_launch(struct desktop *desktop,const struct desk_launch_record *record)
{ (void)desktop; (void)record; return 0; }
static unsigned g18_menu_count(const struct sh_menu *m,const char *label)
{
    unsigned n=0; for (int k=0;k<m->count;k++) if (!strcasecmp(m->items[k].label,label)) n++;
    return n;
}
static void g18_menu_link(unsigned k,const char *source,const char *label,const char *target,const char *arguments)
{
    memset(&d.v3_links[k],0,sizeof(d.v3_links[k]));
    snprintf(d.v3_links[k].source,sizeof(d.v3_links[k].source),"%s",source);
    snprintf(d.v3_links[k].launch.label,sizeof(d.v3_links[k].launch.label),"%s",label);
    snprintf(d.v3_links[k].launch.target,sizeof(d.v3_links[k].launch.target),"%s",target);
    snprintf(d.v3_links[k].launch.arguments,sizeof(d.v3_links[k].launch.arguments),"%s",arguments);
    d.v3_links[k].launch.show=1;
}
static void row_g18_shortcuts(unsigned m)
{
    row_name="G18 shortcut properties and installed menus"; wm_begin(m,1);
    for (unsigned k=0;k<256;k++) g18_icon16[k]=0xff52a984u;
    for (unsigned k=0;k<1024;k++) g18_icon32[k]=0xff52a984u;
    strcpy(d.sh.profile.programs,"/Users/Test/Start Menu/Programs");
    d.v3_link_icon=g18_icon_snapshot;
    d.v3_links_list=NULL;
    if (!d.v3_links) d.v3_links=calloc(DESK_LINKS,sizeof(*d.v3_links));
    assert(d.v3_links); d.v3_link_count=3;
    for (unsigned k=0;k<3;k++) {
        memset(&d.v3_links[k],0,sizeof(d.v3_links[k]));
        strcpy(d.v3_links[k].launch.label,k ? "Viewer" : "Editor");
        strcpy(d.v3_links[k].launch.target,"C:\\Programs\\EDITOR.EXE");
        d.v3_links[k].launch.show=1;
    }
    strcpy(d.v3_links[0].source,"/Users/Test/Start Menu/Programs/Vendor/Tools/Editor.lnk");
    strcpy(d.v3_links[1].source,"/Windows/Start Menu/Programs/Vendor/Viewer.lnk");
    strcpy(d.v3_links[2].source,"/Users/Test/Start Menu/Programs/Other/Tools/Viewer.lnk");
    desk_menu_open(&d,SH_MENU_PROGRAMS,4,DESK_TOPBAR); step("installed top-level folders");
    int vendor=0,other=0;
    for (int k=0;k<d.sh.menus[0].count;k++) {
        struct sh_item *it=&d.sh.menus[0].items[k];
        if (!strcmp(it->label,"Vendor")) { vendor++; assert(it->action==SH_ACT_SUBMENU); }
        if (!strcmp(it->label,"Other")) other++;
        assert(strcmp(it->label,"Editor"));
    }
    assert(vendor==1 && other==1);
    desk_menu_open(&d,SH_LINK_MENU_BASE+1,30,60); step("installed Vendor submenu");
    assert(d.sh.menus[0].count==2);
    assert(!strcmp(d.sh.menus[0].items[0].label,"Tools"));
    assert(d.sh.menus[0].items[0].arg==SH_LINK_MENU_BASE+2);
    desk_menu_open(&d,SH_LINK_MENU_BASE+2,60,80); step("installed nested Tools submenu");
    assert(d.sh.menus[0].count==1 && d.sh.menus[0].items[0].action==SH_ACT_WIN32_LINK && d.sh.menus[0].items[0].arg==0);
    d.v3_links_list=g18_pending_snapshot; d.v3_links_next=0; g18_snapshot_polls=0;
    desk_links_refresh(&d); assert(!g18_snapshot_polls); step("displayed installed menu retains its link identities");
    desk_menu_close(&d);
    desk_links_refresh(&d); assert(g18_snapshot_polls==1); d.v3_links_list=NULL;
    d.v3_link_save=g18_save_shortcut; g18_shortcut_saves=0;
    int (*properties_launch)(struct desktop *,const struct desk_program *)=d.launch;
    d.launch=g18_find_target_launch;g18_find_folder[0]=0;
    desk_shortcut_properties(&d,0,0);
    assert(!strcmp(g18_find_folder,"--properties=/Users/Test/Start Menu/Programs/Vendor/Tools/Editor.lnk"));
    d.sh.menu_owner=0;desk_menu_open(&d,SH_MENU_LINK_ITEM,20,60);step("installed shortcut context menu");
    /* deskicons: Open, Send To, Cut, Copy, Create Shortcut, Find Target..., Delete (fx-w98audit), Properties. */
    int find=-1,remove=-1,create=-1;
    for (int k=0;k<d.sh.menus[0].count;k++) {
        if (!strcmp(d.sh.menus[0].items[k].label,"Find Target...")) find=k;
        if (d.sh.menus[0].items[k].action==SH_ACT_LINK_DELETE) remove=k;
        if (d.sh.menus[0].items[k].action==SH_ACT_START_SHORTCUT) create=k;
    }
    assert(find>0 && remove>find && create>0 && !strcmp(d.sh.menus[0].items[0].label,"Open"));
    d.sh.menus[0].hot=find;tap(DU_KEY_ENTER);
    assert(!strcmp(g18_find_folder,"--find-target=/Users/Test/Start Menu/Programs/Vendor/Tools/Editor.lnk"));
    d.launch=properties_launch;
    /* Failed launches retain the captured-source repair editor. */
    desk_shortcut_properties(&d,0,1);
    int index=d.focus; assert(index>=0 && d.clients[index].internal==DESK_INTERNAL_SHORTCUT);
    assert(!strcmp(d.sh.shortcut_source,d.v3_links[0].source));
    strcpy(d.sh.shortcut_number,"-2");
    desk_animation_finish(&d);   /* fx-deskopen: the window is on the screen when its zoom ends, whole */
    step("shortcut properties opened");
    struct desk_box preview=desk_content(&d.clients[index]);
    assert((d.pixels[(size_t)(preview.y+8)*d.width+preview.x+12]&0xffffffu)==0x52a984u);
    int (*saved_launch)(struct desktop *,const struct desk_program *)=d.launch;
    d.launch=g18_find_target_launch; g18_find_folder[0]=0;
    desk_internal_click(&d,index,preview.x+20,preview.y+290);
    assert(!strcmp(g18_find_folder,"--select=/Programs/EDITOR.EXE"));
    /* Each letter uses Files' shared mapping; spaces remain one literal argument. */
    for (char drive='A';drive<='Z';drive++) {
        snprintf(d.sh.shortcut_record.target,sizeof(d.sh.shortcut_record.target),"%c:\\Program Files\\Editor.exe",drive);
        desk_internal_click(&d,index,preview.x+20,preview.y+290);
        char expected[260];
        if (drive=='C') strcpy(expected,"--select=/Program Files/Editor.exe");
        else snprintf(expected,sizeof(expected),"--select=/mnt/%c/Program Files/Editor.exe",drive-'A'+'a');
        assert(!strcmp(g18_find_folder,expected));
    }
    strcpy(d.sh.shortcut_record.target,"https://example.com/"); g18_find_folder[0]=0;
    desk_internal_click(&d,index,preview.x+20,preview.y+290); assert(!g18_find_folder[0]);
    strcpy(d.sh.shortcut_record.target,"C:\\Programs\\EDITOR.EXE");
    d.launch=saved_launch; step("Find Target selects the target on every drive");
    desk_internal_click(&d,index,preview.x+120,preview.y+55); step("Target focus after Find Target");
    /* The input path must repaint a modified Target and moving field focus. */
    tap(DU_KEY_BACKSPACE); step("shortcut target edit");
    assert(!strcmp(d.sh.shortcut_record.target,"C:\\Programs\\EDITOR.EX"));
    strcpy(d.sh.shortcut_record.target,"C:\\Programs\\EDITOR.EXE");
    key(DU_KEY_LCTRL,1);tap(0x1e);key(DU_KEY_LCTRL,0);
    assert(!strcmp(d.sh.shortcut_record.target,"C:\\Programs\\EDITOR.EXE"));
    struct du_widget *edit=du_get(d.sh.shortcut_editor,100);assert(edit->anchor==0 && edit->cursor==strlen(edit->text));
    assert(!du_clipboard_set_n("C:/café.exe",12));
    key(DU_KEY_LCTRL,1);tap(0x2f);key(DU_KEY_LCTRL,0);assert(!strcmp(d.sh.shortcut_record.target,"C:/café.exe"));
    key(DU_KEY_LCTRL,1);tap(0x2c);key(DU_KEY_LCTRL,0);assert(!strcmp(d.sh.shortcut_record.target,"C:\\Programs\\EDITOR.EXE"));
    key(DU_KEY_LCTRL,1);tap(0x1e);tap(0x2e);key(DU_KEY_LCTRL,0);assert(!strcmp(du_clipboard_get(),d.sh.shortcut_record.target));
    d.sh.cfg.keyboard=CFG_KEYS_IT;
    key(DU_KEY_RALT,1);tap(0x27);key(DU_KEY_RALT,0);assert(!strcmp(d.sh.shortcut_record.target,"@"));
    key(DU_KEY_LCTRL,1);tap(0x2c);key(DU_KEY_LCTRL,0);
    d.sh.cfg.keyboard=CFG_KEYS_US;
    step("shortcut selection paste undo and AltGr");
    tap(DU_KEY_TAB); step("shortcut arguments focus"); tap(0x1e); step("shortcut arguments edit");
    assert(!strcmp(d.sh.shortcut_record.arguments,"a"));
    tap(DU_KEY_TAB); step("shortcut Start in focus"); tap(0x30); step("shortcut Start in edit");
    assert(!strcmp(d.sh.shortcut_record.directory,"b"));
    tap(DU_KEY_TAB); tap(0x12); step("shortcut key capture"); assert(d.sh.shortcut_record.hotkey==0x645u);
    tap(DU_KEY_BACKSPACE); step("shortcut key removed"); assert(!d.sh.shortcut_record.hotkey);
    tap(DU_KEY_TAB); tap(DU_KEY_SPACE); step("shortcut Run minimized"); assert(d.sh.shortcut_record.show==7);
    tap(DU_KEY_SPACE); step("shortcut Run maximized"); assert(d.sh.shortcut_record.show==3);
    tap(DU_KEY_SPACE); step("shortcut Run normal"); assert(d.sh.shortcut_record.show==1);
    struct desk_box content=desk_content(&d.clients[index]);
    desk_internal_click(&d,index,content.x+12+172+8,content.y+290); step("Change Icon opens group list"); assert(d.sh.shortcut_picker);
    tap(DU_KEY_ESC); step("Change Icon cancellation preserves fields"); assert(!d.sh.shortcut_picker && !d.sh.shortcut_record.icon[0]);
    const char *fixture=getenv("G18_ICON_FILE");
    if (fixture) {
        strcpy(d.sh.shortcut_record.icon,fixture);
        desk_internal_click(&d,index,content.x+12+172+8,content.y+290); step("Change Icon lists generated PE groups");
        char key[300];snprintf(key,sizeof(key),"%s|0",fixture);assert(du_file_icon_groups(key)==20);
        tap(DU_KEY_TAB);tap(DU_KEY_TAB);tap(DU_KEY_END); step("Change Icon last page keyboard selection");
        assert(d.sh.shortcut_icon_selected==19 && d.sh.shortcut_icon_page==1);
        tap(DU_KEY_ENTER); step("Change Icon selection accepted");
        assert(!d.sh.shortcut_picker && !strcmp(d.sh.shortcut_number,"19"));
        strcpy(d.sh.shortcut_record.icon,"");strcpy(d.sh.shortcut_number,"-2");
    }
    desk_internal_click(&d,index,content.x+120,content.y+48+5*32+5); step("Manual icon path editing");
    tap(0x17); step("shortcut icon path edit"); assert(!strcmp(d.sh.shortcut_record.icon,"i"));
    desk_internal_click(&d,index,content.x+12+344+8,content.y+290); step("explicit target repair saves");
    assert(g18_shortcut_saves==1 && g18_saved_record.icon_index==-2 && !strcmp(g18_saved_record.arguments,"a"));
    tap(DU_KEY_ESC); step("shortcut properties cancelled and exposed"); assert(!d.clients[index].window);
    /* An invalid replacement never reaches the worker and keeps the sheet. */
    desk_shortcut_properties(&d,0,1); index=d.focus; step("missing shortcut target repair dialog");
    strcpy(d.sh.shortcut_number,"9999999999999999999999");
    d.sh.shortcut_field=12; tap(DU_KEY_ENTER); step("overflowing icon index rejected");
    assert(g18_shortcut_saves==1 && d.clients[index].window);
    strcpy(d.sh.shortcut_number,"0"); strcpy(d.sh.shortcut_record.target,"relative.exe");
    tap(DU_KEY_ENTER); step("relative target rejected"); assert(g18_shortcut_saves==1);
    tap(DU_KEY_ESC); step("invalid replacement cancelled");
    d.v3_link_save=NULL;
    d.v3_links[0].launch.hotkey=0x645;
    d.v3_link_read=g18_read_shortcut; d.v3_launch=g18_launch_shortcut; g18_hotkey_launches=0;
    key(0x1d,1); key(0x38,1); key(0x12,1); step("global shortcut hotkey launches");
    assert(g18_hotkey_launches==1);
    key(0x12,2); step("shortcut hotkey repeat suppressed"); assert(g18_hotkey_launches==1);
    key(0x12,0); key(0x38,0); key(0x1d,0); step("shortcut hotkey released");
    tap(0x12); step("plain typing does not launch shortcut"); assert(g18_hotkey_launches==1);
    /* A Start Menu tree created by an installer merges into the built-in groups: one Games group, one entry per
     * program (same name or same target), no "Programs folder" pseudo-item, and the folder's own shortcut is listed. */
    d.v3_launch=g18_menu_launch; d.v3_link_read=NULL; d.v3_link_count=4;
    g18_menu_link(0,"/Users/Test/Start Menu/Programs/Games/Quake III Arena Demo.lnk","Quake III Arena Demo",
                  "C:\\Program Files\\Quake III Arena Demo\\quake3.exe","");
    g18_menu_link(1,"/Users/Test/Start Menu/Programs/Games/DOOM (shareware).lnk","DOOM (shareware)","/Programs/dosbox",
                  "\"--name=DOOM\" \"\\DOOM\\DOOM.EXE -config CIUKI.CFG\"");
    g18_menu_link(2,"/Users/Test/Start Menu/Programs/Games/Doom again.lnk","Doom again","/Programs/dosbox",
                  "\"--name=DOOM\" \"\\DOOM\\DOOM.EXE -config CIUKI.CFG\"");
    g18_menu_link(3,"/Users/Test/Start Menu/Programs/Games/Vendor Game.lnk","Vendor Game","C:\\Vendor\\GAME.EXE","");
    desk_menu_open(&d,SH_MENU_PROGRAMS,4,DESK_TOPBAR); step("merged Programs menu");
    assert(g18_menu_count(&d.sh.menus[0],"Games")==1);
    assert(!g18_menu_count(&d.sh.menus[0],"Programs folder"));
    desk_menu_open(&d,SH_MENU_GAMES,60,80); step("merged Games menu");
    assert(g18_menu_count(&d.sh.menus[0],"Quake III Arena Demo")==1);   /* installer-created shortcut; no built-in record */
    assert(!g18_menu_count(&d.sh.menus[0],"Install Quake III Arena Demo"));
    assert(g18_menu_count(&d.sh.menus[0],"DOOM (shareware)")==1);
    assert(!g18_menu_count(&d.sh.menus[0],"Doom again"));
    assert(g18_menu_count(&d.sh.menus[0],"Vendor Game")==1);
    /* The classic Windows-style games sit in Games > Classic Games, never in Programs or directly in Games. */
    assert(!g18_menu_count(&d.sh.menus[0],"Minesweeper") && !g18_menu_count(&d.sh.menus[0],"Solitaire"));
    desk_menu_close(&d);
    /* A synthetic game's original identity survives target/argument edits.
     * Its saved icon/hotkey and launch use the ordinary link snapshot. */
    strcpy(d.sh.profile.root,"/Users/Test"); char source[260];
    assert(!desk_builtin_path(source,d.sh.profile.root,"dosbox",desk_games[4].command));
    g18_menu_link(0,source,"Edited Duke comment","C:\\Programs\\EDITOR.EXE","--custom");
    d.v3_links[0].desktop=2;d.v3_links[0].launch.hotkey=0x645;d.v3_link_count=1;
    d.v3_launch=g18_launch_shortcut;d.v3_link_read=g18_read_shortcut;
    desk_menu_open(&d,SH_MENU_GAMES,60,80);step("persisted synthetic game menu");
    int game=-1;
    for (int i=0;i<d.sh.menus[0].count;i++) if (!strcmp(d.sh.menus[0].items[i].label,desk_games[4].label)) game=i;
    assert(game>=0 && d.sh.menus[0].items[game].action==SH_ACT_WIN32_LINK && d.sh.menus[0].items[game].arg==0);
    unsigned launches=g18_hotkey_launches;d.sh.menus[0].hot=game;tap(DU_KEY_ENTER);step("synthetic game launches persisted target");
    assert(g18_hotkey_launches==launches+1);
    key(0x1d,1);key(0x38,1);tap(0x12);key(0x38,0);key(0x1d,0);step("synthetic shortcut hotkey");
    assert(g18_hotkey_launches==launches+2);
    d.v3_launch=NULL;
    d.v3_link_read=NULL;
    wm_end();
}

#endif
