/* SPDX-License-Identifier: MIT -- fx-bc-fm1: Windows 98 Explorer menus with
 * cascading submenus, the Tools menu, Text Labels and Map Drive toolbar
 * buttons, the Favorites and History Explorer Bars, Favorites subfolders and
 * the operation-named multi-level Undo, through the production controller,
 * toolkit and worker. Frames compare an incremental with a full redraw. */
#include "replay_base.h"
#include "fake_vfs.h"
#include "../../../apps/files/app.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include "../../../apps/desktop/customize_io.h"
#include "files_wait.h"
#include "../../../apps/netshare/browse_view.h"
static struct files_app app;
static struct du_ui ui;
static uint32_t pixels[760*520];
static uint64_t clock_ns=1000000000ull;
static const char *frame_dir;
enum { BACK=1, CUT=4, COPY=5, PASTE=6, REFRESH=25, ADDRESS=100, PLACES=103, HEADER=104, TREE=105, LIST=107,
       OPTIONS=310, TOOLBARS=381, STATUS_BAR=382, BAR_NONE=383, BAR_FOLDERS=384, STANDARD_BAR=385, ADDRESS_BAR=386,
       MAP=390, DISCONNECT=391, TEXT_LABELS=392, BAR_FAVORITES=393, BAR_HISTORY=394, BAR_SEARCH=395,
       GOTO=396, TOOLS_FIND=397, FIND_COMPUTER=398, FIND_PEOPLE=399, BAR=120,
       FAVORITE_ADD=700, FAVORITE_ORGANIZE=701, FAVORITE_REFRESH=703, FAVORITE_BASE=720, D_FIND=228, D_FAVORITE=230,
       LINKS=379, D_FAV_ORGANIZE=231, D_FAV_NEWFOLDER, D_FAV_RENAME, D_FAV_MOVE, D_FAV_DELETE, D_FAV_CREATE_IN, D_FAV_ERROR,
       W_LINKS_LABEL_ID=122, W_LINK_MORE_ID=124, W_LINK0_ID=130 };
#define FAV_ITEM(slot,index) (0x10000+(slot)*0x1000+(index))
static void frame(const char *name)
{
    du_render(&ui);
    uint32_t *before=malloc(sizeof(pixels)); assert(before); memcpy(before,pixels,sizeof(pixels));
    ui.dirty=1; du_render(&ui); assert(!memcmp(before,pixels,sizeof(pixels))); free(before);
    if (!frame_dir) return;
    char path[1200]; snprintf(path,sizeof(path),"%s/%s.xrgb",frame_dir,name);
    FILE *f=fopen(path,"wb"); assert(f); size_t bytes=(size_t)ui.canvas.width*ui.canvas.height*4; assert(fwrite(pixels,1,bytes,f)==bytes); fclose(f);
    snprintf(path,sizeof(path),"%s/%s.size",frame_dir,name); f=fopen(path,"w"); assert(f); fprintf(f,"%d %d\n",ui.canvas.width,ui.canvas.height); fclose(f);
}
static struct du_widget *widget(int id) { return du_get(&ui,id); }
/* The deepest open cascade (round 2: cascades nest, du_ui.cascade[]). */
#define SUB (ui.cascades?ui.cascade[ui.cascades-1].items:NULL)
#define SUB_COUNT (ui.cascades?ui.cascade[ui.cascades-1].count:0u)
#define SUB_ITEM (ui.cascades?ui.cascade[ui.cascades-1].item:-1)
#define SUB_PARENT (ui.cascades?ui.cascade[ui.cascades-1].parent:-1)
static void event(unsigned type,unsigned code,int value,int value2)
{
    clock_ns+=10000000ull;
    struct ciuki_input_event e={.type=type,.code=code,.value=value,.value2=value2,.monotonic_ns=clock_ns};
    du_input(&ui,&e); files_test_wait(&app);
}
static void motion(int x,int y) { event(CIUKI_INPUT_MOTION,0,x,y); }
static void button(int down) { event(CIUKI_INPUT_BUTTON,1,down,0); }
static void click(int x,int y) { motion(x,y); button(1); button(0); }
static void key(unsigned code) { event(CIUKI_INPUT_KEY,code,1,0); event(CIUKI_INPUT_KEY,code,0,0); }
static void chord(unsigned mod,unsigned code) { event(CIUKI_INPUT_KEY,mod,1,0); key(code); event(CIUKI_INPUT_KEY,mod,0,0); }
static void settle(void) { files_test_wait(&app); }
static void activate(int id) { struct du_event e={.type=DU_EV_ACTIVATE,.id=id}; files_event(&ui,&e,&app); settle(); }
static void press_widget(int id) { struct du_rect b=widget(id)->box; click(b.x+8,b.y+b.h/2); }
static void dialog_pick(unsigned index) { struct du_rect b=du_dialog_button(&ui,index); click(b.x+b.w/2,b.y+b.h/2); settle(); }
static void start(const char *path) { memset(&app,0,sizeof(app)); du_init(&ui,pixels,760,520); assert(!files_setup(&app,&ui,&fake_vfs,path)); }
static int find(const char *name)
{ for (unsigned i=0;i<app.model.count;i++) if (!strcmp(app.model.entries[i].name,name)) return (int)i; return -1; }
static int item_index(const struct du_menu_item *items,unsigned count,int id)
{ for (unsigned i=0;i<count;i++) if (items[i].id==id && !(items[i].flags&DU_ITEM_SEPARATOR)) return (int)i; return -1; }
static int item_top(const struct du_menu_item *items,unsigned index,struct du_rect box)
{
    int at=box.y+3;
    for (unsigned i=0;i<index;i++) at+=items[i].flags&DU_ITEM_SEPARATOR?DU_MENU_SEP_H:DU_MENU_ITEM_H;
    return at;
}
/* Mouse: open a menu-bar title, rest on a cascading item, click a child. */
static void cascade_click(unsigned menu,int parent,int child)
{
    struct du_rect title=du_menu_title(&ui,menu); click(title.x+title.w/2,title.y+title.h/2);
    assert(ui.menu==(int)menu);
    const struct du_menu *m=&ui.menus[menu];
    struct du_rect box=du_menu_box(&ui,m->items,m->count,title.x,title.y+title.h);
    int at=item_index(m->items,m->count,parent); assert(at>=0);
    int y=item_top(m->items,(unsigned)at,box)+DU_MENU_ITEM_H/2;
    motion(box.x+30,y); assert(SUB && SUB_PARENT==at);
    struct du_rect size=du_menu_box(&ui,SUB,SUB_COUNT,0,0);
    struct du_rect sub=du_menu_box(&ui,SUB,SUB_COUNT,box.x+box.w-3,item_top(m->items,(unsigned)at,box)-3);
    assert(sub.w==size.w);
    int k=item_index(SUB,SUB_COUNT,child); assert(k>=0);
    motion(box.x+box.w-6,y);          /* along the parent item, into the child */
    motion(sub.x+30,item_top(SUB,(unsigned)k,sub)+DU_MENU_ITEM_H/2);
    assert(SUB && SUB_ITEM==k && ui.menu_item==at);
    button(1); button(0); settle();
}
static int network_calls[4], network_result;
static int network(struct files_app *a,int command) { (void)a; assert(command>=1 && command<=3); network_calls[command]++; return network_result; }
static char spawned[3][128];
static int spawn(struct files_app *a,const char *program,char *const argv[])
{
    (void)a; snprintf(spawned[0],sizeof(spawned[0]),"%s",program);
    snprintf(spawned[1],sizeof(spawned[1]),"%s",argv[1]?argv[1]:"");
    snprintf(spawned[2],sizeof(spawned[2]),"%s",argv[1] && argv[2]?argv[2]:""); return 7;
}
static void job_wait(void)
{
    for (unsigned i=0;app.job_active && i<5000;i++) {
        struct du_event e={.type=DU_EV_TICK,.id=1}; files_event(&ui,&e,&app);
        struct timespec pause={.tv_nsec=1000000}; nanosleep(&pause,NULL);
    }
    settle(); assert(!app.job_active);
}

static void menu_tests(void)
{
    fake_image_tree(); start("/Documents");
    static const char *const labels[]={"&File","&Edit","&View","&Go","F&avorites","&Tools","&Help"};
    assert(ui.menu_count==7);
    for (unsigned i=0;i<7;i++) assert(!strcmp(ui.menus[i].label,labels[i]));
    const struct du_menu *view=&ui.menus[2];
    assert(view->items[0].id==TOOLBARS && (view->items[0].flags&DU_ITEM_SUBMENU) && view->items[1].id==STATUS_BAR &&
           view->items[2].id==380 && (view->items[2].flags&DU_ITEM_SUBMENU));
    assert(item_index(view->items,view->count,OPTIONS)>item_index(view->items,view->count,REFRESH));
    const struct du_menu *tools=&ui.menus[5];
    assert(tools->items[0].id==TOOLS_FIND && (tools->items[0].flags&DU_ITEM_SUBMENU));
    assert(item_index(tools->items,tools->count,MAP)>0 && item_index(tools->items,tools->count,DISCONNECT)>0);
    int go=item_index(tools->items,tools->count,GOTO); assert(go>0 && tools->items[go].key==0x22 && tools->items[go].modifiers==DU_CTRL);
    assert(ui.menus[1].items[0].id==FILES_UNDO && (ui.menus[1].items[0].flags&DU_ITEM_DISABLED) && !strcmp(ui.menus[1].items[0].label,"&Undo"));
    /* Keyboard: Right opens View > Toolbars, Left closes it, Enter runs a child. */
    du_menu_open(&ui,2,1); assert(ui.menu_item==0 && !SUB);
    key(DU_KEY_RIGHT); assert(SUB==app.toolbars_items && SUB_COUNT==5 && SUB_ITEM==0 && ui.menu==2);
    assert((SUB[0].flags&DU_ITEM_CHECKED) && (SUB[1].flags&DU_ITEM_CHECKED) && !(SUB[2].flags&DU_ITEM_CHECKED) && (SUB[4].flags&DU_ITEM_CHECKED));
    frame("fm1-view-toolbars");
    key(DU_KEY_LEFT); assert(!SUB && ui.menu==2 && ui.menu_item==0);
    key(DU_KEY_RIGHT); key(DU_KEY_DOWN); key(DU_KEY_DOWN); key(DU_KEY_DOWN); assert(SUB_ITEM==4);   /* the separator is skipped */
    int list_y=widget(LIST)->box.y;
    key(DU_KEY_ENTER); assert(ui.menu<0 && !SUB && (app.navigation.hidden&FM_HIDE_LABELS));
    assert(!widget(BACK)->text[0] && widget(BACK)->box.h==26 && widget(LIST)->box.y==list_y-13);
    frame("fm1-text-labels-off");
    /* Esc closes only the child; the mnemonic opens and runs a child. */
    du_menu_open(&ui,2,1); key(DU_KEY_RIGHT); key(DU_KEY_ESC); assert(!SUB && ui.menu==2); key(DU_KEY_ESC); assert(ui.menu<0);
    du_menu_open(&ui,2,1); key(DU_KEY_RIGHT); key(0x14 /* T */); assert(!(app.navigation.hidden&FM_HIDE_LABELS) && widget(BACK)->box.h==39);
    /* Mouse: rest on View > Explorer Bar, click Favorites; the bar shows instead of the tree. */
    cascade_click(2,380,BAR_FAVORITES);
    assert((app.navigation.hidden&FM_BAR_MASK)==FM_BAR_FAVORITES && !(app.navigation.hidden&FM_HIDE_TREE));
    assert(!widget(BAR)->hidden && widget(TREE)->hidden && widget(PLACES)->hidden && !strcmp(widget(HEADER)->text,"Favorites"));
    cascade_click(2,380,BAR_FOLDERS); assert(!widget(TREE)->hidden && widget(BAR)->hidden && !strcmp(widget(HEADER)->text,"Folders"));
    /* Moving to another parent item closes the child (Windows cascades). */
    struct du_rect title=du_menu_title(&ui,2); click(title.x+title.w/2,title.y+title.h/2);
    struct du_rect box=du_menu_box(&ui,view->items,view->count,title.x,title.y+title.h);
    motion(box.x+30,item_top(view->items,0,box)+5); assert(SUB==app.toolbars_items);
    frame("fm1-cascade-hover");
    motion(box.x+30,item_top(view->items,1,box)+5); assert(!SUB && ui.menu_item==1);
    key(DU_KEY_ESC);
    /* Tools: Ctrl+G goes to the Address Bar; Find > Files or Folders. */
    du_focus(&ui,LIST); chord(DU_KEY_LCTRL,0x22); assert(du_focused(&ui)==ADDRESS);
    du_focus(&ui,LIST);
    du_menu_open(&ui,5,1); key(DU_KEY_RIGHT); assert(SUB==app.find_sub_items && SUB_COUNT==3);
    assert((SUB[1].flags&DU_ITEM_DISABLED) && (SUB[2].flags&DU_ITEM_DISABLED));   /* no network client, no launcher */
    frame("fm1-tools-find");
    key(DU_KEY_ENTER); assert(app.find_window && app.find_form && !du_dialog_id(&ui));
    /* Explorer Bar > Search is Find Files or Folders. */
    activate(BAR_SEARCH); assert(app.find_window && app.find_form && !du_dialog_id(&ui));
    /* fx-w98audit: New Search (Windows 98's third Find button) clears the criteria. */
    struct du_widget *named=widget(W_LINK0_ID+1); assert(named->kind==DU_EDIT && !widget(154)->hidden && !strcmp(widget(154)->text,"N&ew Search"));
    du_set_text(named,"*.txt"); widget(W_LINK0_ID+6)->value=0;   /* Include subfolders off */
    press_widget(154); settle();
    assert(!strcmp(widget(W_LINK0_ID+1)->text,"") && widget(W_LINK0_ID+6)->value && app.find_edit.recursive && !app.find_edit.named[0] && app.find_page==0);
    /* A direct command still offers the same choices as a popup. */
    activate(TOOLBARS); assert(ui.popup && ui.popup_count==5 && ui.popup[4].id==TEXT_LABELS && ui.popup[2].id==LINKS); key(DU_KEY_ESC);
    files_destroy(&app); fake_assert_clean();
    puts("PASS fx-bc-fm1 menus: File/Edit/View/Go/Favorites/Tools/Help, cascading Toolbars/Explorer Bar/Find by keyboard and mouse, Text Labels, Ctrl+G, Search");
}

static void favorite_confirm(void) { assert(du_dialog_id(&ui)==D_FAVORITE); dialog_pick(0); settle(); }
#define FAV "/Windows/Favorites"
static void make_link(const char *folder,const char *name,const char *target)
{
    struct fm_model *m=calloc(1,sizeof(*m)); assert(m); fm_init(m,&fake_vfs); snprintf(m->path,FM_PATH,"%s",folder);
    struct desk_launch_record record={.show=1}; char link[FM_PATH];
    snprintf(record.target,sizeof(record.target),"%s",target); snprintf(record.label,sizeof(record.label),"%.20s",name);
    assert(!fm_shortcut_named(m,&record,name,link)); fm_destroy(m); free(m);
}
static void menu_to(int index)
{ for (unsigned i=0;ui.menu_item!=index && i<64;i++) key(DU_KEY_DOWN); assert(ui.menu_item==index); }
static void bar_click(unsigned row) { struct du_rect r=du_list_row(widget(BAR),row); click(r.x+r.w/2,r.y+r.h/2); }
static int bar_find(const char *text)
{ for (unsigned i=0;i<app.bar_count;i++) if (!strcmp(app.bar_rows[i].text[0],text)) return (int)i; return -1; }
static void favorites_tests(void)
{
    fake_image_tree(); unsetenv("USERPROFILE");
    start("/Documents"); fake_create("/Documents/Sub",FM_DIR);
    /* Add Favorite asks for the name, defaulting to the folder's. */
    activate(FAVORITE_ADD); assert(du_dialog_id(&ui)==D_FAVORITE && !strcmp(ui.dialog.items[5].text,"Documents"));
    assert(!strcmp(ui.dialog.items[6].text,"Create in:  Favorites") && !strcmp(ui.dialog.items[2].text,"Create &in..."));
    frame("fm1-add-favorite");
    du_set_text(&ui.dialog.items[5],"My Papers"); favorite_confirm();
    assert(app.favorite_count==1 && !strcmp(app.favorite_paths[0],FAV "/My Papers.lnk"));
    /* An invalid name keeps the dialog open with the reason (Windows file-name rules). */
    activate(FAVORITE_ADD); du_set_text(&ui.dialog.items[5],"bad:name"); dialog_pick(0);
    assert(du_dialog_id(&ui)==D_FAVORITE && strstr(ui.dialog.items[7].text,"characters") && app.favorite_count==1);
    du_dialog_close(&ui);
    activate(FAVORITE_ADD); key(DU_KEY_ESC); assert(!du_dialog_id(&ui) && app.favorite_count==1);
    /* Subfolders cascade (folders first), read when they open; an empty one shows (Empty). */
    fake_create(FAV "/Links",FM_DIR); fake_create(FAV "/Empty",FM_DIR);
    make_link(FAV "/Links","Sub folder","/Documents/Sub");
    activate(FAVORITE_REFRESH);
    assert(app.favorite_count==3 && !strcmp(app.favorite_labels[0],"Empty") && !strcmp(app.favorite_labels[1],"Links") &&
           !strcmp(app.favorite_labels[2],"My Papers") && app.favorite_folder[0] && app.favorite_folder[1] && !app.favorite_folder[2]);
    const struct du_menu *fav=&ui.menus[4];
    assert(fav->count==8 && fav->items[5].id==FAVORITE_BASE && (fav->items[5].flags&DU_ITEM_SUBMENU) && (fav->items[6].flags&DU_ITEM_SUBMENU) &&
           !(fav->items[7].flags&DU_ITEM_SUBMENU));
    du_menu_open(&ui,4,1); menu_to(6); key(DU_KEY_RIGHT);
    assert(ui.cascades==1 && SUB==app.fav_slot_items[1] && SUB_COUNT==1 && SUB[0].id==FAV_ITEM(1,0) && !strcmp(SUB[0].label,"Sub folder"));
    frame("fm1-favorites-cascade");
    key(DU_KEY_ESC); assert(!SUB && ui.menu==4); key(DU_KEY_ESC); assert(ui.menu<0);
    assert(!files_navigate(&app,"/System"));
    cascade_click(4,FAVORITE_BASE+1,FAV_ITEM(1,0)); assert(!strcmp(app.model.path,"/Documents/Sub"));
    du_menu_open(&ui,4,1); menu_to(5); key(DU_KEY_RIGHT);
    assert(SUB_COUNT==1 && (SUB[0].flags&DU_ITEM_DISABLED) && !strcmp(SUB[0].label,"(Empty)")); key(DU_KEY_ESC); key(DU_KEY_ESC);
    /* Accelerator lookups never list a Favorites folder (no I/O from a key). */
    int before=fake_operations; chord(DU_KEY_LCTRL,0x22); assert(du_focused(&ui)==ADDRESS && fake_operations==before); du_focus(&ui,LIST);
    /* The Favorites Explorer Bar: folders open in place on a click (Windows 98 bars). */
    activate(BAR_FAVORITES); assert(!widget(BAR)->hidden && app.bar_count==3 && widget(BAR)->count==3);
    assert(app.bar_rows[1].children && !app.bar_rows[1].expanded);
    bar_click(1); assert(app.bar_count==4 && app.bar_rows[1].expanded && !strcmp(app.bar_rows[2].text[0],"Sub folder") && app.bar_rows[2].depth==1);
    frame("fm1-bar-favorites");
    bar_click(3); assert(!strcmp(app.model.path,"/Documents"));   /* My Papers */
    du_focus(&ui,LIST); key(0x40); assert(du_focused(&ui)==BAR);   /* F6 reaches the bar */
    key(0x40); assert(du_focused(&ui)==ADDRESS);
    key(DU_KEY_ESC);
    du_focus(&ui,BAR); widget(BAR)->active=2; key(DU_KEY_ENTER); assert(!strcmp(app.model.path,"/Documents/Sub"));
    bar_click(1); assert(app.bar_count==3);   /* a second click closes the folder */
    activate(BAR_FAVORITES); assert((app.navigation.hidden&FM_HIDE_TREE) && widget(BAR)->hidden);   /* chosen again: closed */
    files_destroy(&app); fake_assert_clean();
    puts("PASS fx-bc-fm1 Favorites: Add Favorite name/invalid/cancel, folders-first cascades read on demand and (Empty), Favorites bar folders opening in place, F6");
}

/* Review P2 (round 2): with the top level full, a subfolder's entries were
 * never read and its cascade showed "(Empty)"; a full root lost entries. */
static void favorites_full_tests(void)
{
    fake_image_tree(); unsetenv("USERPROFILE"); fake_create("/Windows",FM_DIR); fake_create(FAV,FM_DIR);
    char name[32];
    for (unsigned i=0;i<23;i++) { snprintf(name,sizeof(name),"Link %02u",i); make_link(FAV,name,"/Documents"); }
    fake_create(FAV "/Folder",FM_DIR); make_link(FAV "/Folder","Inside","/System");
    start("/Documents");
    assert(app.favorite_count==24 && app.favorite_folder[0] && !strcmp(app.favorite_labels[0],"Folder") && !app.favorite_more);
    du_menu_open(&ui,4,1); menu_to(5); key(DU_KEY_RIGHT);
    assert(SUB_COUNT==1 && !strcmp(SUB[0].label,"Inside") && !(SUB[0].flags&DU_ITEM_DISABLED));
    key(DU_KEY_ENTER); assert(!strcmp(app.model.path,"/System"));
    /* Beyond the menu's capacity the rest stays reachable: More Favorites... */
    make_link(FAV,"Link 23","/Documents"); make_link(FAV,"Link 24","/Documents"); activate(FAVORITE_REFRESH);
    const struct du_menu *fav=&ui.menus[4];
    assert(app.favorite_count==24 && app.favorite_more && fav->items[fav->count-1].id==702 && !strcmp(fav->items[fav->count-1].label,"&More Favorites..."));
    files_destroy(&app); fake_assert_clean();
    puts("PASS fx-bc-fm1 full Favorites: a subfolder of a full top level lists its entries, More Favorites beyond the menu");
}

/* Favorites cascade to every depth (DU_SUBMENU_DEPTH levels; the deepest
 * folder item opens the folder). */
static void favorites_depth_tests(void)
{
    fake_image_tree(); unsetenv("USERPROFILE"); fake_create("/Windows",FM_DIR); fake_create(FAV,FM_DIR);
    char path[FM_PATH]="" FAV;
    for (unsigned i=1;i<=17;i++) { size_t n=strlen(path); snprintf(path+n,sizeof(path)-n,"/L%u",i); fake_create(path,FM_DIR); }
    make_link(FAV "/L1/L2/L3","Deep link","/Games");
    start("/Documents");
    du_menu_open(&ui,4,1); menu_to(5); key(DU_KEY_RIGHT);
    assert(ui.cascades==1 && !strcmp(SUB[0].label,"L2"));
    key(DU_KEY_RIGHT); key(DU_KEY_RIGHT);
    assert(ui.cascades==3 && SUB_COUNT==2 && !strcmp(SUB[0].label,"L4") && !strcmp(SUB[1].label,"Deep link") && SUB_ITEM==0);
    frame("fm1-favorites-deep");
    key(DU_KEY_LEFT); assert(ui.cascades==2); key(DU_KEY_RIGHT); assert(ui.cascades==3);
    key(DU_KEY_ESC); key(DU_KEY_ESC); key(DU_KEY_ESC); key(DU_KEY_ESC); assert(ui.menu<0 && !ui.cascades);
    du_menu_open(&ui,4,1); menu_to(5);
    for (unsigned i=0;i<20 && (ui.cascades==0 || (SUB[0].flags&DU_ITEM_SUBMENU));i++) key(DU_KEY_RIGHT);
    assert(ui.cascades==DU_SUBMENU_DEPTH && !strcmp(SUB[0].label,"L17") && !(SUB[0].flags&DU_ITEM_SUBMENU));
    key(DU_KEY_ENTER); assert(!strcmp(app.model.path,path));   /* the deepest folder opens */
    /* The mouse reaches the fourth level too. */
    struct du_rect title=du_menu_title(&ui,4); click(title.x+title.w/2,title.y+title.h/2);
    struct du_rect box=du_menu_level_box(&ui,0);
    motion(box.x+30,item_top(ui.menus[4].items,5,box)+DU_MENU_ITEM_H/2); assert(ui.cascades==1);
    for (unsigned level=1;level<3;level++) { box=du_menu_level_box(&ui,level); motion(box.x+30,box.y+3+DU_MENU_ITEM_H/2); assert(ui.cascades==level+1); }
    box=du_menu_level_box(&ui,3); motion(box.x+30,box.y+3+DU_MENU_ITEM_H+DU_MENU_ITEM_H/2); assert(SUB_ITEM==1);
    button(1); button(0); settle();
    assert(ui.menu<0 && !strcmp(app.model.path,"/Games"));
    files_destroy(&app); fake_assert_clean();
    puts("PASS fx-bc-fm1 Favorites depth: cascades to the 16th level by keyboard and mouse, the deepest folder opens");
}

/* Review 1119 P2: the bar's depth guard must not hide a loaded listing.
 * Exercise the boundary with free cache slots through real toolkit input. */
static void favorites_bar_depth_tests(void)
{
    for (unsigned mode=0;mode<5;mode++) {
        fake_image_tree(); unsetenv("USERPROFILE"); fake_create("/Windows",FM_DIR); fake_create(FAV,FM_DIR);
        char path[FM_PATH]="" FAV;
        for (unsigned i=1;i<=DU_SUBMENU_DEPTH+1;i++) {
            size_t n=strlen(path); snprintf(path+n,sizeof(path)-n,"/L%u",i); fake_create(path,FM_DIR);
        }
        make_link(path,"Inside","/Games");
        char deeper[FM_PATH]; assert(!fm_join(deeper,path,"L18")); fake_create(deeper,FM_DIR);
        make_link(deeper,"Deeper","/System");
        start("/Documents"); activate(BAR_FAVORITES);
        app.split=480; files_layout(&app);   /* deep rows remain visible to mouse input */
        du_focus(&ui,BAR);
        for (unsigned depth=0;depth<DU_SUBMENU_DEPTH;depth++) {
            assert(widget(BAR)->active==depth && app.bar_rows[depth].depth==depth && !app.bar_rows[depth].expanded);
            key(DU_KEY_RIGHT);
            assert(app.bar_rows[depth].expanded && !strcmp(app.model.path,"/Documents"));
            key(DU_KEY_DOWN);
        }
        int row=bar_find("L17"); assert(row==DU_SUBMENU_DEPTH && widget(BAR)->active==(unsigned)row);
        unsigned cached=0;
        for (unsigned i=0;i<FILES_FAVDIRS;i++) if (app.favdirs[i]) cached++;
        assert(cached==DU_SUBMENU_DEPTH && cached<FILES_FAVDIRS && app.bar_open_count==DU_SUBMENU_DEPTH);
        assert(!app.bar_rows[row].expanded && !app.favorites_pending);
        if (!mode) frame("fm1-favorites-bar-depth");
        if (!mode) {
            struct du_rect r=du_list_row(widget(BAR),(unsigned)row);
            click(r.x+r.w-30,r.y+r.h/2);   /* to the right of the deep row's indent */
        }
        else if (mode==1) {
            struct du_rect r=du_list_row(widget(BAR),(unsigned)row);
            click(r.x+9+row*16,r.y+DU_ROW/2);   /* expand glyph */
        } else key(mode==2?DU_KEY_ENTER:mode==3?DU_KEY_RIGHT:0x4e /* keypad + */);
        assert(!strcmp(app.model.path,path) && find("Inside.lnk")>=0 && find("L18")>=0);
        row=bar_find("L17"); assert(row>=0 && !app.bar_rows[row].expanded);
        assert(app.bar_open_count==DU_SUBMENU_DEPTH && !app.favorites_pending && bar_find("(Loading...)")<0);
        for (unsigned i=0;i<FILES_FAVDIRS;i++) assert(!app.favdirs[i] || !fm_same_path(app.favdirs[i]->path,path));
        if (!mode) frame("fm1-favorites-bar-depth-open");
        /* Both the leaf shortcut and a still deeper folder are reachable (fx-explorerkeys: Enter opens the selected
         * item, Windows 98 Keyboard Guide 1.6.1, so each row is selected first). */
        du_focus(&ui,LIST); fm_select(&app.model,(unsigned)find("Inside.lnk"),0); files_update(&app); key(DU_KEY_ENTER);
        assert(!strcmp(app.model.path,"/Games"));
        assert(!files_navigate(&app,path)); settle();
        du_focus(&ui,LIST); fm_select(&app.model,(unsigned)find("L18"),0); files_update(&app); key(DU_KEY_ENTER);
        assert(!strcmp(app.model.path,deeper) && find("Deeper.lnk")>=0);
        du_focus(&ui,LIST); fm_select(&app.model,(unsigned)find("Deeper.lnk"),0); files_update(&app); key(DU_KEY_ENTER);
        assert(!strcmp(app.model.path,"/System"));
        /* Collapsing/reopening the boundary's parent still works in place. */
        du_focus(&ui,BAR); widget(BAR)->active=(unsigned)row;
        key(DU_KEY_LEFT); key(DU_KEY_LEFT); assert(bar_find("L17")<0 && app.bar_open_count==DU_SUBMENU_DEPTH-1);
        key(DU_KEY_RIGHT); assert(bar_find("L17")>=0 && app.bar_open_count==DU_SUBMENU_DEPTH);
        files_destroy(&app); fake_assert_clean();
    }
    puts("PASS fx-bc-fm1 Favorites bar depth: mouse row/glyph, Enter/Right/keypad + open the boundary folder with free cache slots; shortcuts, deeper folders and parent collapse remain reachable");
}

/* Review 1011 P1: a cached listing is still borrowed by menu invalidation
 * when the worker publishes a changed listing. Exercise real re-open/refresh
 * paths, including descendants whose parent rows change. */
static void favorites_reload_tests(void)
{
    fake_image_tree(); unsetenv("USERPROFILE"); fake_create("/Windows",FM_DIR); fake_create(FAV,FM_DIR);
    fake_create(FAV "/Folder",FM_DIR); fake_create(FAV "/Folder/Child",FM_DIR);
    make_link(FAV "/Folder/Child","Deep","/Games"); make_link(FAV "/Folder","Old","/Documents");
    start("/Documents");
    du_menu_open(&ui,4,1); menu_to(5); key(DU_KEY_RIGHT);
    assert(SUB_COUNT==2 && !strcmp(SUB[1].label,"Old")); key(DU_KEY_ESC);
    make_link(FAV "/Folder","New wider label after external change","/System");
    key(DU_KEY_RIGHT);   /* ASan: old labels used to be freed before reload measured them. */
    assert(SUB_COUNT==3 && !strcmp(SUB[1].label,"New wider label after external change"));
    frame("fm1-favorites-reloaded");
    du_menu_close(&ui);
    activate(BAR_FAVORITES); bar_click(0);
    assert(bar_find("Old")>=0);
    du_menu_open(&ui,4,1); menu_to(5); key(DU_KEY_RIGHT);
    key(DU_KEY_RIGHT); assert(ui.cascades==2 && !strcmp(SUB[0].label,"Deep"));
    assert(!fake_vfs.rename(fake_vfs.ctx,FAV "/Folder/Child",FAV "/Folder/Renamed child"));
    assert(!fake_vfs.unlink(fake_vfs.ctx,FAV "/Folder/Old.lnk"));
    activate(FAVORITE_REFRESH);
    assert(ui.cascades==1 && SUB_COUNT==2 && !strcmp(SUB[0].label,"Renamed child"));
    assert(bar_find("Old")<0 && bar_find("Renamed child")>=0);
    frame("fm1-favorites-refresh-bar");
    /* Stale-cache cleanup and eviction must ignore closed menu slots. */
    du_menu_close(&ui); bar_click(0); activate(FAVORITE_REFRESH);
    du_menu_open(&ui,4,1); menu_to(5); key(DU_KEY_RIGHT);
    assert(SUB_COUNT==2 && !strcmp(SUB[0].label,"Renamed child"));
    files_destroy(&app); fake_assert_clean();
    puts("PASS fx-bc-fm1 Favorites reload: cached labels survive invalidation, changed parents close descendants, bar rows refresh before release, stale cleanup and teardown");
}

static void links_reload_tests(void)
{
    fake_image_tree(); unsetenv("USERPROFILE"); fake_create("/Windows",FM_DIR); fake_create(FAV,FM_DIR);
    fake_create(FAV "/Links",FM_DIR); fake_create(FAV "/Links/Tools",FM_DIR);
    fake_create(FAV "/Links/Tools/Child",FM_DIR); make_link(FAV "/Links/Tools/Child","Deep","/Games");
    make_link(FAV "/Links/Tools","Old","/Documents");
    start("/Documents"); activate(LINKS);
    press_widget(W_LINK0_ID); assert(ui.popup_count==2); key(DU_KEY_ESC);
    make_link(FAV "/Links/Tools","A much wider replacement label","/System");
    press_widget(W_LINK0_ID);  /* Same P1 ordering in popup measurement. */
    assert(ui.popup_count==3 && !strcmp(ui.popup[1].label,"A much wider replacement label"));
    key(DU_KEY_DOWN); key(DU_KEY_RIGHT); assert(ui.cascades==1);
    assert(!fake_vfs.rename(fake_vfs.ctx,FAV "/Links/Tools/Child",FAV "/Links/Tools/Renamed child"));
    activate(FAVORITE_REFRESH);
    assert(ui.popup && !ui.cascades && !strcmp(ui.popup[0].label,"Renamed child"));
    frame("fm1-links-reloaded");
    key(DU_KEY_DOWN); key(DU_KEY_RIGHT); assert(ui.cascades==1 && !strcmp(SUB[0].label,"Deep"));
    /* Refresh the Links root while its overflow popup is shown. */
    key(DU_KEY_ESC); key(DU_KEY_ESC);
    char name[32];
    for (unsigned i=0;i<12;i++) { snprintf(name,sizeof(name),"A long link %02u",i); make_link(FAV "/Links",name,"/Documents"); }
    fake_create(FAV "/Links/ZFolder",FM_DIR); make_link(FAV "/Links/ZFolder","Inside","/Games");
    activate(FAVORITE_REFRESH); press_widget(W_LINK_MORE_ID); assert(ui.popup);
    make_link(FAV "/Links","Another external link","/System"); activate(FAVORITE_REFRESH);
    assert(ui.popup && ui.popup_count==app.link_count-app.fav_slot_first[0]);
    frame("fm1-links-overflow-reloaded");
    files_destroy(&app); fake_assert_clean();
    puts("PASS fx-bc-fm1 Links reload: popup labels survive invalidation, parent refresh closes descendants, overflow and toolbar rebuild, teardown");
}

/* Review 1011 P2: all 24 cache slots pinned by open bar folders. A child
 * must stay reachable without leaving an expanded (Loading...) dead end. */
static void favorites_cache_tests(void)
{
    fake_image_tree(); unsetenv("USERPROFILE"); fake_create("/Windows",FM_DIR); fake_create(FAV,FM_DIR);
    char path[FM_PATH];
    for (unsigned i=0;i<FILES_FAVDIRS;i++) {
        snprintf(path,sizeof(path),FAV "/Folder %02u",i); fake_create(path,FM_DIR);
    }
    fake_create(FAV "/Folder 00/Child",FM_DIR); make_link(FAV "/Folder 00/Child","Inside","/Games");
    start("/Documents"); activate(BAR_FAVORITES);
    for (unsigned i=0;i<FILES_FAVDIRS;i++) {
        char name[32]; snprintf(name,sizeof(name),"Folder %02u",i); int row=bar_find(name); assert(row>=0);
        struct du_event e={.type=DU_EV_CHANGE,.id=BAR,.index=row}; files_event(&ui,&e,&app); settle();
    }
    assert(app.bar_open_count==FILES_FAVDIRS && !app.favorites_pending);
    for (unsigned i=0;i<FILES_FAVDIRS;i++) assert(app.favdirs[i] && app.favdirs[i]->loaded);
    int row=bar_find("Child"); assert(row>=0);
    struct du_event e={.type=DU_EV_CHANGE,.id=BAR,.index=row}; files_event(&ui,&e,&app); settle();
    assert(!strcmp(app.model.path,FAV "/Folder 00/Child") && find("Inside.lnk")>=0);
    assert(app.bar_open_count==FILES_FAVDIRS && !app.favorites_pending);
    row=bar_find("Child"); assert(row>=0 && !app.bar_rows[row].expanded);
    frame("fm1-favorites-cache-full");
    /* The same exhaustion must leave menu cascades and Links reachable. */
    assert(!files_navigate(&app,"/Documents"));
    du_menu_open(&ui,4,1); menu_to(5); key(DU_KEY_RIGHT); key(DU_KEY_RIGHT);
    assert(ui.cascades==2 && SUB_COUNT==1 && !strcmp(SUB[0].label,"Open Folder...") && !(SUB[0].flags&DU_ITEM_SUBMENU));
    key(DU_KEY_ENTER); assert(!strcmp(app.model.path,FAV "/Folder 00/Child"));
    fake_create(FAV "/Links",FM_DIR); fake_create(FAV "/Links/Tools",FM_DIR);
    make_link(FAV "/Links/Tools","Tool","/Games");
    activate(LINKS); assert(!widget(W_LINK_MORE_ID)->hidden);
    press_widget(W_LINK_MORE_ID); assert(!strcmp(app.model.path,FAV "/Links"));
    /* Closing a folder releases a slot; the next child opens in place and
     * must not read any evicted labels retained in closed cascade slots. */
    row=bar_find("Folder 23"); assert(row>=0); e.index=row; files_event(&ui,&e,&app); settle();
    activate(LINKS); activate(LINKS);   /* the released slot now holds the Links root */
    assert(app.link_count==1 && !strcmp(widget(W_LINK0_ID)->text,"Tools"));
    press_widget(W_LINK0_ID); assert(!strcmp(app.model.path,FAV "/Links/Tools"));
    activate(LINKS);   /* let the child reuse the unpinned Links listing */
    row=bar_find("Child"); assert(row>=0); e.index=row; files_event(&ui,&e,&app); settle();
    assert(app.bar_rows[row].expanded && bar_find("Inside")>=0 && !app.favorites_pending);
    files_destroy(&app); fake_assert_clean();
    puts("PASS fx-bc-fm1 Favorites cache exhaustion: bar, cascades and Links open the requested folder, no false expansion or endless loading, released slots reused");
}

/* Review P2 (round 2): the whole typed name is validated and becomes the file
 * name; Create in picks the folder (with Make New Folder). */
static void add_favorite_tests(void)
{
    fake_image_tree(); unsetenv("USERPROFILE");
    start("/Documents");
    char name[300]; memset(name,'n',79); name[79]=0; name[71]=':';
    activate(FAVORITE_ADD); du_set_text(&ui.dialog.items[5],name); dialog_pick(0);
    assert(du_dialog_id(&ui)==D_FAVORITE && strstr(ui.dialog.items[7].text,"characters") && !app.favorite_count);
    du_dialog_close(&ui); settle(); assert(!app.favorite_count);
    memset(name,'x',120); name[120]=0;
    activate(FAVORITE_ADD); du_set_text(&ui.dialog.items[5],name); favorite_confirm();
    char link[FM_PATH]; snprintf(link,sizeof(link),FAV "/%s.lnk",name);
    assert(app.favorite_count==1 && fake_lookup(link)>=0 && strlen(app.favorite_labels[0])==120);
    struct desk_launch_record record; assert(fm_link_read(&fake_vfs,link,&record)>=0 && strlen(record.label)==63 && !strcmp(record.target,"/Documents"));
    memset(name,'y',252); name[252]=0;
    activate(FAVORITE_ADD); du_set_text(&ui.dialog.items[5],name); dialog_pick(0);
    assert(du_dialog_id(&ui)==D_FAVORITE && strstr(ui.dialog.items[7].text,"too long")); du_dialog_close(&ui);
    /* A multibyte name keeps every character (the launch label is cut on a character boundary). */
    char wide[200]=""; for (unsigned i=0;i<40;i++) strcat(wide,"\xc3\xa8");   /* 40 x U+00E8 */
    activate(FAVORITE_ADD); du_set_text(&ui.dialog.items[5],wide); favorite_confirm();
    snprintf(link,sizeof(link),FAV "/%s.lnk",wide);
    assert(fake_lookup(link)>=0 && fm_link_read(&fake_vfs,link,&record)>=0 && strlen(record.label)==62);
    /* Create in: Browse for Folder over Favorites, Make New Folder, back to the name. */
    activate(FAVORITE_ADD); du_set_text(&ui.dialog.items[5],"Placed"); dialog_pick(2);
    assert(du_dialog_id(&ui)==D_FAV_CREATE_IN);
    int make=-1; for (unsigned i=0;i<ui.dialog.count;i++) if (!strcmp(ui.dialog.items[i].text,"&Make New Folder")) make=(int)i;
    assert(make>=0); struct du_rect b=ui.dialog.items[make].box; click(b.x+b.w/2,b.y+b.h/2); settle();
    frame("fm1-create-in");
    key(DU_KEY_ENTER); settle(); assert(fake_lookup(FAV "/New Folder")>=0);
    dialog_pick(0); settle();
    assert(du_dialog_id(&ui)==D_FAVORITE && !strcmp(ui.dialog.items[5].text,"Placed") && !strcmp(ui.dialog.items[6].text,"Create in:  Favorites\\New Folder"));
    frame("fm1-add-favorite-in");
    favorite_confirm(); assert(fake_lookup(FAV "/New Folder/Placed.lnk")>=0);
    files_destroy(&app); fake_assert_clean();
    puts("PASS fx-bc-fm1 Add Favorite: whole-name validation, long and multibyte names kept, too long refused, Create in with Make New Folder");
}

static void organize_click_row(unsigned row) { struct du_rect r=du_list_row(&ui.dialog.items[6],row); click(r.x+20,r.y+r.h/2); }
static int organize_row(const char *label)
{ for (unsigned i=0;i<ui.dialog.items[6].count;i++) if (!strcmp(ui.dialog.items[6].items[i].text[0],label)) return (int)i; return -1; }
static void organize_press(unsigned slot) { struct du_rect r=ui.dialog.items[slot].box; click(r.x+r.w/2,r.y+r.h/2); settle(); }
static void organize_tests(void)
{
    fake_image_tree(); unsetenv("USERPROFILE"); fake_create("/Windows",FM_DIR); fake_create(FAV,FM_DIR);
    fake_create(FAV "/Links",FM_DIR); fake_create(FAV "/Games",FM_DIR);
    make_link(FAV,"Alpha","/Documents"); make_link(FAV,"Beta","/System");
    start("/Documents");
    activate(FAVORITE_ORGANIZE); assert(du_dialog_id(&ui)==D_FAV_ORGANIZE && ui.dialog.items[6].count==4);
    assert(organize_row("Games")==0 && organize_row("Links")==1 && organize_row("Alpha")==2 && organize_row("Beta")==3);
    assert(ui.dialog.items[9].disabled && ui.dialog.items[10].disabled && ui.dialog.items[11].disabled && ui.dialog.items[7].disabled);
    organize_click_row(1); assert(ui.dialog.items[9].disabled && ui.dialog.items[11].disabled);   /* Links: KB 179599 */
    organize_click_row(2); assert(!ui.dialog.items[9].disabled && !ui.dialog.items[10].disabled && !ui.dialog.items[11].disabled);
    frame("fm1-organize");
    /* Rename keeps the shortcut's extension. */
    organize_press(9); assert(du_dialog_id(&ui)==D_FAV_RENAME && !strcmp(ui.dialog.items[2].text,"Alpha"));
    du_set_text(&ui.dialog.items[2],"Gamma"); dialog_pick(0); settle();
    assert(du_dialog_id(&ui)==D_FAV_ORGANIZE && fake_lookup(FAV "/Gamma.lnk")>=0 && fake_lookup(FAV "/Alpha.lnk")<0);
    int g=organize_row("Gamma"); assert(g>=0 && ui.dialog.items[6].items[g].selected);
    organize_press(9); du_set_text(&ui.dialog.items[2],"bad:name"); dialog_pick(0); settle();
    assert(du_dialog_id(&ui)==D_FAV_ERROR); dialog_pick(0); settle(); assert(du_dialog_id(&ui)==D_FAV_ORGANIZE && fake_lookup(FAV "/Gamma.lnk")>=0);
    /* Create Folder. */
    organize_press(8); assert(du_dialog_id(&ui)==D_FAV_NEWFOLDER); du_set_text(&ui.dialog.items[2],"Work"); dialog_pick(0); settle();
    assert(du_dialog_id(&ui)==D_FAV_ORGANIZE && fake_lookup(FAV "/Work")>=0 && organize_row("Work")>=0);
    /* Move to Folder: Browse for Folder over Favorites. */
    organize_click_row((unsigned)organize_row("Gamma")); organize_press(10); assert(du_dialog_id(&ui)==D_FAV_MOVE);
    du_dialog_close(&ui); struct du_event moved={.type=DU_EV_DIALOG,.id=D_FAV_MOVE,.index=0,.text=FAV "/Work"}; files_event(&ui,&moved,&app); settle();
    assert(du_dialog_id(&ui)==D_FAV_ORGANIZE && fake_lookup(FAV "/Work/Gamma.lnk")>=0 && fake_lookup(FAV "/Gamma.lnk")<0);
    /* Delete, after the Windows 98 confirmation. */
    organize_click_row((unsigned)organize_row("Beta")); organize_press(11); assert(du_dialog_id(&ui)==D_FAV_DELETE && strstr(ui.dialog.text,"Beta"));
    dialog_pick(1); settle(); assert(du_dialog_id(&ui)==D_FAV_ORGANIZE && fake_lookup(FAV "/Beta.lnk")>=0);
    organize_click_row((unsigned)organize_row("Beta")); organize_press(11); dialog_pick(0); settle();
    assert(du_dialog_id(&ui)==D_FAV_ORGANIZE && fake_lookup(FAV "/Beta.lnk")<0 && organize_row("Beta")<0);
    /* A folder opens in the list; Up One Level returns. */
    struct du_rect r=du_list_row(&ui.dialog.items[6],(unsigned)organize_row("Work")); click(r.x+20,r.y+r.h/2); click(r.x+20,r.y+r.h/2); settle();
    assert(ui.dialog.items[6].count==1 && organize_row("Gamma")==0 && !strcmp(ui.dialog.items[4].text,"Favorites\\Work") && !ui.dialog.items[7].disabled);
    organize_press(7); assert(!strcmp(ui.dialog.items[4].text,"Favorites") && organize_row("Work")>=0);
    /* fx-w98audit: Enter on a folder in the list opens it (a folder view keeps Enter); on a shortcut it is the default button. */
    organize_click_row((unsigned)organize_row("Work")); assert(ui.dialog.focus==6); key(DU_KEY_ENTER); settle();
    assert(du_dialog_id(&ui)==D_FAV_ORGANIZE && !strcmp(ui.dialog.items[4].text,"Favorites\\Work"));
    organize_press(7); assert(!strcmp(ui.dialog.items[4].text,"Favorites") && organize_row("Work")>=0);
    dialog_pick(0); settle(); assert(!du_dialog_id(&ui) && !app.organize);
    assert(app.favorite_count==3 && !strcmp(app.favorite_labels[2],"Work"));
    files_destroy(&app); fake_assert_clean();
    puts("PASS fx-bc-fm1 Organize Favorites: rename (refused names), create folder, move, delete with confirmation, folders, Links protected");
}

static void links_tests(void)
{
    fake_image_tree(); unsetenv("USERPROFILE"); fake_create("/Windows",FM_DIR); fake_create(FAV,FM_DIR); fake_create(FAV "/Links",FM_DIR);
    make_link(FAV "/Links","Home","/Documents"); make_link(FAV "/Links","Sys","/System");
    fake_create(FAV "/Links/Tools",FM_DIR); make_link(FAV "/Links/Tools","Games","/Games");
    start("/Documents");
    assert(widget(W_LINKS_LABEL_ID)->hidden && widget(W_LINK0_ID)->hidden);
    int list_y=widget(LIST)->box.y;
    cascade_click(2,TOOLBARS,LINKS);
    assert((app.navigation.hidden&FM_SHOW_LINKS) && !widget(W_LINKS_LABEL_ID)->hidden && widget(LIST)->box.y==list_y+27);
    assert(app.link_count==3 && app.link_shown==3 && !strcmp(widget(W_LINK0_ID)->text,"Tools") && !strcmp(widget(W_LINK0_ID+2)->text,"Sys"));
    assert(widget(W_LINK_MORE_ID)->hidden);
    frame("fm1-links");
    press_widget(W_LINK0_ID+2); assert(!strcmp(app.model.path,"/System"));
    /* A folder drops down its contents (Internet Explorer, KB 179232). */
    press_widget(W_LINK0_ID); assert(ui.popup==app.fav_slot_items[0] && ui.popup_count==1 && !strcmp(ui.popup[0].label,"Games"));
    frame("fm1-links-folder");
    key(DU_KEY_DOWN); key(DU_KEY_ENTER); assert(!strcmp(app.model.path,"/Games"));
    files_destroy(&app);
    start("/Documents"); assert(!widget(W_LINKS_LABEL_ID)->hidden && app.link_count==3);   /* per user, persistent */
    /* More links than fit: the rest go to the >> menu. */
    char name[32]; for (unsigned i=0;i<12;i++) { snprintf(name,sizeof(name),"Site number %02u",i); make_link(FAV "/Links",name,"/Documents"); }
    activate(FAVORITE_REFRESH);
    assert(app.link_count==15 && app.link_shown<15 && !widget(W_LINK_MORE_ID)->hidden);
    unsigned shown=app.link_shown;
    press_widget(W_LINK_MORE_ID); assert(ui.popup==app.fav_slot_items[0] && ui.popup_count==15-shown);
    frame("fm1-links-more");
    key(DU_KEY_ESC);
    activate(LINKS); assert(widget(W_LINKS_LABEL_ID)->hidden && widget(LIST)->box.y==list_y);
    files_destroy(&app); fake_assert_clean();
    puts("PASS fx-bc-fm1 Links toolbar: View > Toolbars > Links over Favorites\\Links, links open, folders drop down, >> overflow, persistence");
}

static int64_t history_clock=1793793600;   /* Wednesday 2026-11-04 12:00 UTC */
static int64_t history_now(void) { return history_clock; }
static int opened;
static int shell_open(struct files_app *a,const char *path) { (void)a; (void)path; opened++; return 0; }
static void history_tests(void)
{
    fake_image_tree(); fake_file("/Documents/note.txt",5,1); rb_clock_hook=history_now;
    history_clock=1793793600-9*86400; start("/System");                  /* Monday of last week */
    history_clock=1793793600-2*86400; assert(!files_navigate(&app,"/Games"));   /* this Monday */
    history_clock=1793793600; assert(!files_navigate(&app,"/Documents"));
    app.shell_open=shell_open; int note=find("note.txt"); assert(note>=0);
    struct du_event open={.type=DU_EV_OPEN,.id=LIST,.index=note}; files_event(&ui,&open,&app); assert(opened==1);
    activate(BAR_HISTORY); assert(!widget(BAR)->hidden && !strcmp(widget(HEADER)->text,"History"));
    const char *site=app.system_labels[0][0]?app.system_labels[0]:"Computer";
    /* Oldest first: Last Week, Monday, Today (open, with its site and items by name). */
    assert(app.bar_count==6 && !strcmp(app.bar_rows[0].text[0],"Last Week") && !strcmp(app.bar_rows[1].text[0],"Monday") &&
           !strcmp(app.bar_rows[2].text[0],"Today") && app.bar_rows[2].expanded && !strcmp(app.bar_rows[3].text[0],site) &&
           !strcmp(app.bar_rows[4].text[0],"Documents") && app.bar_rows[4].selected && !strcmp(app.bar_rows[5].text[0],"note.txt"));
    frame("fm1-bar-history");
    bar_click(0); assert(app.bar_count==7 && app.bar_rows[1].depth==1 && !app.bar_rows[1].expanded);
    bar_click(1); assert(app.bar_count==8 && !strcmp(app.bar_rows[2].text[0],"System"));
    bar_click(2); assert(!strcmp(app.model.path,"/System"));
    int row=bar_find("note.txt"); assert(row>=0); bar_click((unsigned)row); assert(opened==2);
    files_destroy(&app);
    start("/Documents"); assert(app.navigation.visits==5 && !widget(BAR)->hidden && bar_find("Monday")>=0);   /* persistent */
    /* Twenty days on, the oldest days have gone (Internet Options default). */
    history_clock=1793793600+19*86400; assert(!files_navigate(&app,"/Games"));
    assert(app.navigation.visits==4 && bar_find("3 Weeks Ago")>=0 && bar_find("Last Week")<0 && bar_find("Today")>=0);
    history_clock=1793793600+21*86400; assert(!files_navigate(&app,"/Programs"));
    assert(app.navigation.visits==2 && bar_find("3 Weeks Ago")<0);
    activate(BAR_FOLDERS); files_destroy(&app); fake_assert_clean(); rb_clock_hook=NULL;
    puts("PASS fx-bc-fm1 History bar: days (Last Week, weekday, Today) oldest first, site and items by name, folders and documents, persistence, 20-day expiry");
}

static void toolbar_tests(void)
{
    fake_image_tree(); start("/Documents");
    assert(widget(MAP)->hidden && widget(DISCONNECT)->hidden);
    /* Folder Options > "Show Map Network Drive button in toolbar" (Windows 98, off by default). */
    activate(OPTIONS); assert(ui.dialog.kind && ui.dialog.items[7].kind==DU_CHECKBOX && !ui.dialog.items[7].value);
    assert(strstr(ui.dialog.items[7].text,"Map Network Drive"));
    ui.dialog.items[7].value=1; frame("fm1-folder-options");
    dialog_pick(0); assert(!du_dialog_id(&ui) && (app.navigation.hidden&FM_SHOW_MAP_DRIVE));
    assert(!widget(MAP)->hidden && !widget(DISCONNECT)->hidden && widget(MAP)->disabled && widget(MAP)->box.x>widget(3)->box.x);
    assert(widget(CUT)->box.x>widget(DISCONNECT)->box.x+widget(DISCONNECT)->box.w);
    int map=item_index(ui.menus[5].items,ui.menus[5].count,MAP); assert(ui.menus[5].items[map].flags&DU_ITEM_DISABLED);
    frame("fm1-map-drive-disabled");
    /* The SMB client's hook enables them (lane nw1 installs it). */
    app.network_command=network; files_update(&app);
    assert(!widget(MAP)->disabled && !(ui.menus[5].items[map].flags&DU_ITEM_DISABLED));
    press_widget(MAP); assert(network_calls[FILES_NET_MAP]==1);
    activate(DISCONNECT); assert(network_calls[FILES_NET_DISCONNECT]==1);
    activate(FIND_COMPUTER); assert(network_calls[FILES_NET_FIND_COMPUTER]==1);
    network_result=-EIO; activate(MAP); assert(du_dialog_id(&ui) && strstr(ui.dialog.text,"failed")); du_dialog_close(&ui); network_result=0;
    frame("fm1-map-drive-buttons");
    activate(TEXT_LABELS); assert(widget(MAP)->box.w==24 && widget(BACK)->box.w==36);
    frame("fm1-icons-only");
    /* Tools > Find > People starts the Find People window. */
    app.spawn=spawn; activate(FIND_PEOPLE); assert(!strcmp(spawned[0],"/Programs/files") && !strcmp(spawned[1],"people:"));
    files_destroy(&app);
    start("/Documents"); assert(!widget(MAP)->hidden && (app.navigation.hidden&FM_HIDE_LABELS));   /* persistent */
    activate(OPTIONS); assert(ui.dialog.items[7].value); ui.dialog.items[7].value=0; dialog_pick(0);
    assert(widget(MAP)->hidden && widget(DISCONNECT)->hidden);
    activate(TEXT_LABELS);
    files_destroy(&app); fake_assert_clean();
    puts("PASS fx-bc-fm1 toolbar: Map Drive/Disconnect by Folder Options, disabled without a network client, hook calls and errors, Text Labels, Find People");
}

static void undo_tests(void)
{
    fake_image_tree(); fake_create("/Documents/Sub",FM_DIR); fake_file("/Documents/a.txt",5,1); fake_file("/Documents/b.txt",7,2);
    start("/Documents");
    /* Rename through F2, then Copy and Paste: two levels, the newest named. */
    int index=find("a.txt"); fm_select(&app.model,(unsigned)index,0); files_update(&app); du_focus(&ui,LIST); key(DU_KEY_F2);
    du_set_text(widget(109),"r.txt"); key(DU_KEY_ENTER); settle();
    activate(REFRESH); assert(app.undo_available && app.undo_verb==3 && !strcmp(ui.menus[1].items[0].label,"&Undo Rename"));
    index=find("b.txt"); fm_select(&app.model,(unsigned)index,0); files_update(&app); activate(COPY);
    assert(!files_navigate(&app,"/Documents/Sub")); activate(PASTE); job_wait();
    assert(fake_lookup("/Documents/Sub/b.txt")>=0 && app.undo_verb==FM_COPY && !strcmp(ui.menus[1].items[0].label,"&Undo Copy"));
    du_menu_open(&ui,1,1); frame("fm1-edit-undo-copy"); key(DU_KEY_ESC);
    /* Ctrl+Z twice: the copy, then the rename. */
    du_focus(&ui,LIST); chord(DU_KEY_LCTRL,0x2c); job_wait();
    assert(fake_lookup("/Documents/Sub/b.txt")<0 && fake_lookup("/Documents/r.txt")>=0);
    assert(app.undo_available && !strcmp(ui.menus[1].items[0].label,"&Undo Rename"));
    struct du_event context={.type=DU_EV_CONTEXT,.id=LIST,.index=-1,.x=300,.y=300}; files_event(&ui,&context,&app);
    int undo=item_index(app.popup,app.popup_count,FILES_UNDO); assert(undo>=0 && !strcmp(app.popup[undo].label,"&Undo Rename")); key(DU_KEY_ESC);
    chord(DU_KEY_LCTRL,0x2c); job_wait();
    assert(fake_lookup("/Documents/a.txt")>=0 && fake_lookup("/Documents/r.txt")<0);
    assert(!app.undo_available && widget(FILES_UNDO)->disabled && !strcmp(ui.menus[1].items[0].label,"&Undo"));
    files_destroy(&app); fake_assert_clean();
    puts("PASS fx-bc-fm1 Undo UI: named Edit/context Undo, two Ctrl+Z levels newest first, disabled when exhausted");
}


#include "files_parity_test.inc"
#include "files_explorer2_test.inc"
#include "files_explorer3_test.inc"
#include "files_renameedit_test.inc"

#include "../../../apps/areatest/points.h"
static void areatest_point_tests(void)
{
    fake_reset(); fake_create("/scratch",FM_DIR); fake_file("/scratch/alpha.txt",17,42);
    fake_file("/scratch/bravo.txt",23,43);fake_file("/scratch/charlie.txt",29,44);
    start("/scratch"); settle();
    int index=find("alpha.txt"); assert(index>=0);
    fm_select(&app.model,(unsigned)index,0); files_update(&app);
    char name[64]; int x=-1,y=-1;
    assert(!files_areatest_selection(&app,name,sizeof(name),&x,&y));
    assert(!strcmp(name,"alpha.txt") && du_list_hit(widget(LIST),x,y)==index);
    assert(widget(LIST)->active==(unsigned)index && app.model.entries[index].selected);
    assert(files_areatest_selection(&app,name,2,&x,&y)==-ENAMETOOLONG);
    app.loading=1; assert(files_areatest_selection(&app,name,sizeof(name),&x,&y)==-ENOENT); app.loading=0;
    widget(LIST)->active=app.model.count;
    assert(files_areatest_selection(&app,name,sizeof(name),&x,&y)==-ENOENT);
    for(unsigned mode=0;mode<4;mode++) {
        widget(LIST)->view=mode==0 ? DU_ICONS:mode==1 ? DU_LIST:mode==2 ? DU_SMALL:DU_DETAILS;files_update(&app);
        for(unsigned item=0;item<app.model.count;item++) {
            fm_select(&app.model,item,0);files_update(&app);
            assert(!files_areatest_selection(&app,name,sizeof(name),&x,&y));
            assert(!strcmp(name,app.model.entries[item].name));
            assert(du_list_hit(widget(LIST),x,y)==(int)item);
        }
        struct at_point_record p={0};assert(!files_areatest_view(&app,&p) && p.total==3);
        assert(p.list_w>12 && p.list_h>12 && p.last_bottom<p.list_y+p.list_h-4);
        click(p.list_x+p.list_w-3,p.list_y+p.list_h-3);
        assert(!files_areatest_view(&app,&p) && !p.selected);
        motion(p.list_x+p.list_w-3,p.list_y+p.list_h-3);button(1);
        motion(p.list_x+2,p.list_y+2);button(0);
        assert(!files_areatest_view(&app,&p) && p.selected==3);
        app.loading=1;assert(files_areatest_view(&app,&p)==-ENOENT);app.loading=0;
    }
    files_destroy(&app); fake_assert_clean();
    puts("PASS fx-bc-fm1 self-test pointer target follows real selected list row without changing selection");
}

int main(int argc,char **argv)
{
    if (argc>1 && !strcmp(argv[1],"--areatest-point")) { areatest_point_tests(); return 0; }
    if (argc>2 && !strcmp(argv[2],"--third-pass")) { frame_dir=argv[1]; third_pass_tests(); return 0; }
    if (argc>2 && !strcmp(argv[2],"--second-pass")) { frame_dir=argv[1]; second_pass_tests(); return 0; }
    if (argc>2 && !strcmp(argv[2],"--parity-layout")) { frame_dir=argv[1]; parity_layout_tests(); return 0; }
    if (argc>2 && !strcmp(argv[2],"--parity")) { frame_dir=argv[1]; parity_tests(); return 0; }
    if (argc>2 && !strcmp(argv[2],"--renameedit")) { frame_dir=argv[1]; renameedit_files_tests(); return 0; }
    if (argc>1 && !strcmp(argv[1],"--reload-favorites")) { favorites_reload_tests(); return 0; }
    if (argc>1 && !strcmp(argv[1],"--reload-links")) { links_reload_tests(); return 0; }
    if (argc>1 && !strcmp(argv[1],"--cache-full")) { favorites_cache_tests(); return 0; }
    if (argc>1 && !strcmp(argv[1],"--bar-depth")) { favorites_bar_depth_tests(); return 0; }
    setvbuf(stdout,NULL,_IONBF,0); frame_dir=argc>1?argv[1]:NULL;
    menu_tests(); favorites_tests(); favorites_full_tests(); favorites_depth_tests(); add_favorite_tests();
    organize_tests(); links_tests(); history_tests(); toolbar_tests(); undo_tests();
    favorites_reload_tests(); links_reload_tests(); favorites_cache_tests(); favorites_bar_depth_tests();
    return 0;
}
