/* SPDX-License-Identifier: MIT -- fx-files-nav, production controller and toolkit. */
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
static int raw_setup(struct files_app *a,struct du_ui *u,const struct fm_vfs *fs,const char *path) { return files_setup(a,u,fs,path); }
static int raw_navigate(struct files_app *a,const char *path) { return files_navigate(a,path); }
static void raw_event(struct du_ui *u,const struct du_event *e,void *arg) { files_event(u,e,arg); }
#include "files_wait.h"
#include "object_summary_fixtures.h"
static struct files_app app;
static struct du_ui ui;
static uint32_t pixels[760*520];
static uint64_t clock_ns=1000000000ull;
static int opened,closed;
static char opened_path[FM_PATH];
static const char *frame_dir;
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
static int shell_open(struct files_app *a,const char *path)
{ (void)a; opened++; snprintf(opened_path,sizeof(opened_path),"%s",path); return 0; }
static void close_app(struct files_app *a) { (void)a; closed++; }
enum { BACK=1,FORWARD=2,UP=3,ICONS=18,DETAILS=20,SORT_NAME=21,ADDRESS=100,LIST=107,
       RENAME=109,ARRANGE=360,AUTO=361,LINEUP=362 };
static struct du_widget *widget(int id) { return du_get(&ui,id); }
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
static void activate(int id) { struct du_event e={.type=DU_EV_ACTIVATE,.id=id}; files_event(&ui,&e,&app); }
static void press_widget(int id,int arrow)
{ struct du_rect b=widget(id)->box; click(arrow?b.x+b.w-5:b.x+8,b.y+b.h/2); }
static void start(const char *path)
{ memset(&app,0,sizeof(app)); app.shell_open=shell_open; du_init(&ui,pixels,760,520); assert(!files_setup(&app,&ui,&fake_vfs,path)); }
static void menu_click(const struct du_menu_item *items,unsigned count,int x,int y,int id)
{
    struct du_rect box=du_menu_box(&ui,items,count,x,y); int at=box.y+3;
    for (unsigned i=0;i<count;i++) {
        int h=items[i].flags&DU_ITEM_SEPARATOR?DU_MENU_SEP_H:DU_MENU_ITEM_H;
        if (items[i].id==id && !(items[i].flags&DU_ITEM_SEPARATOR)) { click(box.x+30,at+h/2); return; }
        at+=h;
    }
    assert(!"menu item missing");
}
static void view_pick(int id)
{
    struct du_rect title=du_menu_title(&ui,2); click(title.x+title.w/2,title.y+title.h/2);
    menu_click(app.view_items,app.menus[2].count,title.x,title.y+title.h,id);
}
static void popup_pick(int id)
{
    if (ui.cascades) {
        unsigned level=ui.cascades-1;
        for (unsigned i=0;i<ui.cascade[level].count;i++) {
            int at=ui.cascade[level].item;
            if (at>=0 && ui.cascade[level].items[at].id==id) { key(DU_KEY_ENTER); return; }
            key(DU_KEY_DOWN);
        }
        assert(!"cascade item missing");
    }
    menu_click(app.popup,app.popup_count,ui.popup_x,ui.popup_y,id);
}
static void dialog_pick(unsigned index)
{ struct du_rect b=du_dialog_button(&ui,index); click(b.x+b.w/2,b.y+b.h/2); }
static int find(const char *name)
{ for (unsigned i=0;i<app.model.count;i++) if (!strcmp(app.model.entries[i].name,name)) return (int)i; return -1; }
static void edit_address(const char *text)
{
    du_focus(&ui,ADDRESS); du_set_text(widget(ADDRESS),text);
    struct du_event e={.type=DU_EV_CHANGE,.id=ADDRESS}; files_event(&ui,&e,&app);
}
static void job_wait(void)
{
    for (unsigned i=0;app.job_active && i<5000;i++) {
        struct du_event e={.type=DU_EV_TICK,.id=1}; files_event(&ui,&e,&app);
        struct timespec pause={.tv_nsec=1000000}; nanosleep(&pause,NULL);
    }
    files_test_wait(&app); assert(!app.job_active);
}
static void model_tests(void)
{
    fake_image_tree();
    struct fm_navigation *n=calloc(1,sizeof(*n)),*loaded=calloc(1,sizeof(*loaded)); assert(n && loaded);
    for (unsigned i=0;i<30;i++) { char path[32]; snprintf(path,sizeof(path),"/folder%u",i); fm_address_visit(n,path); }
    assert(n->count==25 && !strcmp(n->addresses[0],"/folder29") && !strcmp(n->addresses[24],"/folder5"));
    fm_address_visit(n,"/FOLDER10"); assert(n->count==25 && !strcmp(n->addresses[0],"/FOLDER10"));
    struct fm_folder_view *v=fm_folder_view(n,"/Documents",0); v->auto_arrange=0; v->widths[0]=287;
    fm_folder_view(n,"/Documents",1)->widths[0]=129;
    fm_address_visit(n,"zip:/Documents/archive.zip|folder/");
    fm_folder_view(n,"zip:/Documents/archive.zip|folder/",0);
    fake_short_io=1; assert(!fm_navigation_save(&fake_vfs,n)); assert(!fm_navigation_load(&fake_vfs,loaded));
    assert(!memcmp(n,loaded,sizeof(*n))); fake_short_io=0;
    int record=fake_lookup("/system/settings/files.navigation"); assert(record>=0);
    struct fake_node *stored=&fake_nodes[record]; unsigned bytes=(unsigned)stored->meta.size;
    unsigned char *owner=malloc(bytes);assert(owner);memcpy(owner,stored->data,bytes);
    unsigned hidden=n->hidden;n->hidden^=1;
    assert(!setenv("CIUKI_AREATEST_OBSERVE","1",1));
    assert(!fm_navigation_save(&fake_vfs,n));
    assert(stored->meta.size==bytes && !memcmp(owner,stored->data,bytes));
    assert(!unsetenv("CIUKI_AREATEST_OBSERVE"));n->hidden=hidden;free(owner);
    /* fx-bc-fm1 round 2: CIUKNAV3 (flags, then the History visits count);
     * CIUKNAV2 (flags) and CIUKNAV1 records still load. */
    assert(!memcmp(stored->data,"CIUKNAV4",8) && bytes>=24);
    stored->meta.size-=56+16*n->folders; bytes=(unsigned)stored->meta.size; memcpy(stored->data,"CIUKNAV3",8);
    assert(!fm_navigation_load(&fake_vfs,loaded) && !memcmp(n,loaded,sizeof(*n)));
    memmove(stored->data+20,stored->data+24,bytes-24); memcpy(stored->data,"CIUKNAV2",8); stored->meta.size-=4; bytes-=4;
    assert(!fm_navigation_load(&fake_vfs,loaded) && !loaded->visits && loaded->count==25 && loaded->folder[0].widths[0]==287);
    memmove(stored->data+16,stored->data+20,bytes-20); memcpy(stored->data,"CIUKNAV1",8); stored->meta.size-=4;
    assert(!fm_navigation_load(&fake_vfs,loaded) && !loaded->hidden && loaded->count==25 && loaded->folder[0].widths[0]==287);
    assert(!fm_navigation_save(&fake_vfs,n));
    record=fake_lookup("/system/settings/files.navigation"); stored=&fake_nodes[record];
    /* fx-bc-fm1: bits 4-7 are Text Labels, Map Drive and the Explorer Bar; the fourth bar value and higher bits are invalid. */
    stored->data[16]=0xC0; assert(fm_navigation_load(&fake_vfs,loaded)==-EINVAL);
    stored->data[16]=0; stored->data[17]=8; assert(fm_navigation_load(&fake_vfs,loaded)==-EINVAL);   /* fx-ntfswrite round 4: bit 10 is valid now */
    stored->data[17]=4; assert(!fm_navigation_load(&fake_vfs,loaded) && loaded->hidden==FM_PLAIN_NTFS);   /* "Show ... NTFS files in color" cleared */
    stored->data[17]=2;assert(!fm_navigation_load(&fake_vfs,loaded) && loaded->hidden==FM_HIDE_INFOTIPS);
    assert(!fm_navigation_infotips(&fake_vfs));
    stored->data[17]=1; assert(fm_navigation_infotips(&fake_vfs));assert(!fm_navigation_load(&fake_vfs,loaded) && loaded->hidden==FM_SHOW_LINKS);   /* round 2: Links */
    stored->data[17]=0; stored->data[16]=FM_BAR_HISTORY|FM_SHOW_MAP_DRIVE|FM_HIDE_LABELS;
    assert(!fm_navigation_load(&fake_vfs,loaded) && loaded->hidden==(FM_BAR_HISTORY|FM_SHOW_MAP_DRIVE|FM_HIDE_LABELS));
    loaded->hidden=0xC0; assert(fm_navigation_save(&fake_vfs,loaded)==-EINVAL);
    assert(!fm_navigation_save(&fake_vfs,n) && !fm_navigation_load(&fake_vfs,loaded));
    assert(!fm_navigation_save(&fake_vfs,n));
    record=fake_lookup("/system/settings/files.navigation"); fake_nodes[record].data[0]='x';
    assert(fm_navigation_load(&fake_vfs,loaded)==-EINVAL && !memcmp(n,loaded,sizeof(*n)));
    assert(!fm_navigation_save(&fake_vfs,n));
    /* fx-bc-fm1 round 2: dated History visits: one per item and local day,
     * newest first, 20 days kept, saved and validated with the record. */
    const int64_t day=86400, wednesday=1793793600;
    fm_history_visit(n,"/Documents",0,wednesday-9*day); fm_history_visit(n,"/Games",0,wednesday-2*day);
    fm_history_visit(n,"/Documents",0,wednesday); fm_history_visit(n,"/Documents/a.txt",1,wednesday+60);
    fm_history_visit(n,"/Documents",0,wednesday+120);
    assert(n->visits==4 && !strcmp(n->visit[0].path,"/Documents") && n->visit[0].when==wednesday+120 && n->visit[1].document &&
           !strcmp(n->visit[3].path,"/Documents") && n->visit[3].when==wednesday-9*day);
    int weekday; assert(fm_local_day(wednesday,&weekday)==fm_local_day(wednesday-9*day,NULL)+9 && weekday==3);
    assert(!fm_navigation_save(&fake_vfs,n) && !fm_navigation_load(&fake_vfs,loaded) && !memcmp(n,loaded,sizeof(*n)));
    record=fake_lookup("/system/settings/files.navigation"); stored=&fake_nodes[record]; bytes=(unsigned)stored->meta.size;
    unsigned last=bytes-56-16*n->folders-16-(unsigned)strlen("/Documents");   /* the oldest visit: when, document, length, path */
    assert(!memcmp(stored->data+last+16,"/Documents",10));
    stored->data[last+12]++; assert(fm_navigation_load(&fake_vfs,loaded)==-EINVAL); stored->data[last+12]--;
    stored->data[last+8]=2; assert(fm_navigation_load(&fake_vfs,loaded)==-EINVAL); stored->data[last+8]=0;
    stored->data[last+16]='x'; assert(fm_navigation_load(&fake_vfs,loaded)==-EINVAL); stored->data[last+16]='/';
    stored->data[20]=FM_VISITS+1; assert(fm_navigation_load(&fake_vfs,loaded)==-EINVAL); stored->data[20]=4;
    assert(!fm_navigation_load(&fake_vfs,loaded) && loaded->visits==4);
    for (unsigned i=0;i<FM_VISITS+5;i++) { char path[32]; snprintf(path,sizeof(path),"/v%u",i); fm_history_visit(n,path,0,wednesday+200+i); }
    assert(n->visits==FM_VISITS && !strcmp(n->visit[0].path,"/v100"));
    fm_history_visit(n,"/late",0,wednesday+21*day); assert(n->visits==1 && !strcmp(n->visit[0].path,"/late"));   /* 20 days */
    n->visits=0; assert(!fm_navigation_save(&fake_vfs,n));
    fake_create("/Windows",FM_DIR); fake_create("/Windows/Profiles",FM_DIR);
    fake_create("/Windows/Profiles/alice",FM_DIR); fake_create("/Windows/Profiles/bob",FM_DIR);
    assert(!setenv("USERPROFILE","/Windows/Profiles/alice",1)); n->hidden=15; assert(!fm_navigation_save(&fake_vfs,n));
    assert(!setenv("USERPROFILE","/Windows/Profiles/bob",1)); assert(fm_navigation_load(&fake_vfs,loaded)==-ENOENT);
    assert(!setenv("USERPROFILE","/Windows/Profiles/alice",1)); assert(!fm_navigation_load(&fake_vfs,loaded));
    assert(loaded->count==25 && loaded->hidden==15); unsetenv("USERPROFILE");
    struct fm_model *m=calloc(1,sizeof(*m)); assert(m); fm_init(m,&fake_vfs);
    fake_file("/Documents/known.txt",1,0);
    assert(!fm_navigate(m,"/Documents")); int at=-1;
    for (unsigned i=0;i<m->count;i++) if (!strcmp(m->entries[i].name,"known.txt")) { at=(int)i; break; }
    assert(at>=0); assert(fm_extension_changes(m,(unsigned)at,"renamed.zzz"));
    assert(!fm_extension_changes(m,(unsigned)at,"bad/name"));
    m->hide_extensions=1; assert(!fm_extension_changes(m,(unsigned)at,"renamed.zzz"));
    m->entries[at].name=fm_entries_name(m->entries,"unknown.zzz");   /* filesperf4: names live in the array's pool */
    assert(fm_extension_changes(m,(unsigned)at,"unknown.bin")); /* unknown extensions remain displayed */
    m->entries[at].meta.type=FM_DIR; assert(!fm_extension_changes(m,(unsigned)at,"unknown.bin"));
    m->hide_extensions=0;
    struct fm_completions *c=calloc(1,sizeof(*c)); assert(c);
    fake_create("/Documents/Alpha",FM_DIR); fake_create("/Documents/Alpine",FM_DIR); fake_file("/Documents/Also.txt",1,0);
    fake_create("/Documents/Alhidden",FM_DIR); fake_nodes[fake_lookup("/Documents/Alhidden")].meta.attributes=CIUKI_ATTR_HIDDEN;
    assert(!fm_complete(m,"C:\\Documents\\al",c)); assert(c->count==3 && strstr(c->paths[0],"Alpha"));
    assert(!fm_complete(m,"C:\\Documents\\Alpha\\",c) && !c->count);
    /* fx-sshchk round 3 decision 6: the address bar completes C:\mnt only when Folder Options show protected
     * files; round 6: "Hide protected operating system files" alone decides for this hidden system folder
     * (on by default, as Windows), "Show hidden files" does not */
    fake_create("/mnt",FM_DIR); fake_create("/Media",FM_DIR);
    assert(m->hide_system==1 && !m->show_hidden);
    assert(!fm_complete(m,"C:\\m",c) && c->count==1 && strstr(c->paths[0],"Media"));
    m->show_hidden=1; assert(!fm_complete(m,"C:\\m",c) && c->count==1);
    m->hide_system=0; assert(!fm_complete(m,"C:\\m",c) && c->count==2);
    m->show_hidden=0; assert(!fm_complete(m,"C:\\m",c) && c->count==2);
    m->hide_system=1;
    assert(!fm_complete(m,"C:\\Documents\\al",c) && c->count==3);   /* Alhidden stays hidden */
    m->show_hidden=1; assert(!fm_complete(m,"C:\\Documents\\al",c) && c->count==4); m->show_hidden=0;
    char resolved[FM_PATH]; int directory=0;
    assert(!fm_address_resolve(m,"c:\\documents\\KNOWN.TXT",resolved,&directory) && !directory && strstr(resolved,"known.txt"));
    for (unsigned i=0;i<30;i++) { char path[64]; snprintf(path,sizeof(path),"/Documents/Prefix%02u",i); fake_create(path,FM_DIR); }
    assert(!fm_complete(m,"C:\\Documents\\pre",c) && c->count==25);
    fm_destroy(m); free(m); free(c); free(n); free(loaded); fake_assert_clean();
    puts("PASS navigation model: 25-entry deduplicated MRU, short I/O, corruption, per-user isolation, independent folder/search widths, prefix/filter/trailing slash, extensions");
}
static void ui_tests(void)
{
    fake_image_tree(); fake_create("/Documents/Alpha",FM_DIR); fake_create("/Documents/Alpine",FM_DIR);
    fake_file("/Documents/one.txt",5,1); fake_file("/Documents/two.bin",4096,2);
    fake_file("/Documents/a very long visible file name.txt",20,1);
    start("/Documents");
    assert(widget(FILES_UNDO)->disabled);
    assert(!files_navigate(&app,"/system")); assert(!files_navigate(&app,"/Programs"));
    press_widget(BACK,1); assert(ui.popup && app.popup_count==2);
    frame("navigation-back-history");
    assert(strstr(app.popup[0].label,"System") && strstr(app.popup[1].label,"Documents"));
    key(DU_KEY_DOWN); key(DU_KEY_DOWN); key(DU_KEY_ENTER);
    assert(!strcmp(app.model.path,"/Documents") && app.model.history_at==0 && app.model.history_count==3);
    press_widget(FORWARD,1); assert(app.popup_count==2);
    /* Mouse-pick the second Forward entry. */
    struct du_rect pb=du_menu_box(&ui,app.popup,app.popup_count,ui.popup_x,ui.popup_y);
    click(pb.x+20,pb.y+3+DU_MENU_ITEM_H+DU_MENU_ITEM_H/2);
    assert(!strcmp(app.model.path,"/Programs") && app.model.history_at==2);
    chord(DU_KEY_LALT,DU_KEY_LEFT); assert(fm_same_path(app.model.path,"/system"));
    assert(!files_navigate(&app,"/Documents/Alpha"));
    assert(app.model.history_count==3 && widget(FORWARD)->disabled);
    du_focus(&ui,LIST); key(DU_KEY_BACKSPACE); assert(!strcmp(app.model.path,"/Documents"));
    key(DU_KEY_F4); assert(ui.combo_open==widget(ADDRESS) && widget(ADDRESS)->count>=4);
    key(DU_KEY_ESC); assert(!ui.combo_open);
    press_widget(ADDRESS,1); assert(ui.combo_open==widget(ADDRESS)); key(DU_KEY_ESC);
    edit_address("C:\\Documents\\al"); assert(ui.combo_open==widget(ADDRESS) && widget(ADDRESS)->count==2);
    frame("navigation-completion");
    key(DU_KEY_DOWN); key(DU_KEY_DOWN); key(DU_KEY_ENTER); assert(!strcmp(app.model.path,"/Documents/Alpine"));
    key(DU_KEY_BACKSPACE); /* now List has focus */
    edit_address("C:\\Documents\\"); assert(ui.combo_open && ui.combo_hot<0);
    key(DU_KEY_ENTER); assert(!strcmp(app.model.path,"/Documents")); /* keep the typed folder */
    edit_address("C:\\Documents\\al"); key(DU_KEY_ESC); assert(!ui.combo_open && !strcmp(app.model.path,"/Documents"));
    /* A key typed with suggestions open filters the list, rather than doing list type-ahead. */
    edit_address("C:\\Documents\\al"); key(0x19); /* p */
    assert(!strcmp(widget(ADDRESS)->text,"C:\\Documents\\alp") && ui.combo_open && widget(ADDRESS)->count==2);
    key(DU_KEY_UP); key(DU_KEY_ENTER); assert(!strcmp(app.model.path,"/Documents/Alpha"));
    assert(!files_navigate(&app,"/Documents"));
    edit_address("c:\\documents\\ONE."); assert(widget(ADDRESS)->count==1);
    key(DU_KEY_DOWN); key(DU_KEY_ENTER);
    assert(opened==1 && !strcmp(opened_path,"/Documents/one.txt") && !strcmp(app.model.path,"/Documents"));
    press_widget(ADDRESS,1); assert(ui.combo_open && ui.combo_hot==0);
    click(widget(ADDRESS)->box.x+30,widget(ADDRESS)->box.y+widget(ADDRESS)->box.h+2+DU_ROW/2);
    assert(opened==2 && !strcmp(opened_path,"/Documents/one.txt"));
    /* Text editing accelerators still take precedence over file operations. */
    edit_address("C:\\Documents\\no-match");
    ui.undo.w=NULL; /* du_set_text above is an external replacement, not a typing run. */
    chord(DU_KEY_LCTRL,0x1e); /* Ctrl+A in the combo selects text, not files */
    assert(widget(ADDRESS)->anchor==0 && widget(ADDRESS)->cursor==strlen(widget(ADDRESS)->text));
    key(0x1e); assert(!strcmp(widget(ADDRESS)->text,"a"));
    chord(DU_KEY_LCTRL,0x2c); assert(!strcmp(widget(ADDRESS)->text,"C:\\Documents\\no-match"));
    key(DU_KEY_ESC);
    /* Resizing and double-clicking divider preserve sorting and folder identity. */
    struct du_widget *list=widget(LIST); int width=list->columns[0].width;
    int divider=list->box.x+2+width,hy=list->box.y+8;
    motion(divider,hy); button(1); motion(divider+47,hy); button(0);
    assert(list->columns[0].width==width+47); int resized=list->columns[0].width;
    assert(!files_navigate(&app,"/system")); assert(!files_navigate(&app,"/Documents")); assert(list->columns[0].width==resized);
    divider=list->box.x+2+resized; clock_ns+=600000000ull;
    click(divider,hy); click(divider,hy);
    int fit=24;
    for (unsigned i=0;i<list->count;i++) { int n=du_text_width(list->items[i].text[0])+30; if (n>fit) fit=n; }
    assert(list->columns[0].width==fit && !app.model.descending);
    activate(ICONS); activate(ARRANGE); assert(ui.popup && (app.arrange_items[4].flags&DU_ITEM_SEPARATOR) && app.arrange_items[5].label);   /* fx-w98audit: built in arrange_items, never a->popup */
    frame("navigation-arrange");
    key(DU_KEY_UP); key(DU_KEY_ENTER); assert(!fm_folder_view(&app.navigation,app.model.path,0)->auto_arrange);
    int index=find("one.txt"); assert(index>=0); fm_select(&app.model,(unsigned)index,0); files_update(&app);
    char *paths[]={"/Documents/one.txt"},types[]={'F'}; assert(!fm_drag_save(&fake_vfs,paths,types,1));
    struct du_rect body=du_list_body(list);
    files_drag_over(&app,91,0,body.x+body.w-40,body.y+body.h-40,0); assert(app.drag_effect==FM_EFFECT_MOVE);
    files_drag_drop(&app,91,body.x+body.w-40,body.y+body.h-40,FM_EFFECT_MOVE);
    assert(app.model.entries[index].icon_x%76 || app.model.entries[index].icon_y%68);
    frame("navigation-manual-icons");
    struct du_rect label=du_list_label(list,(unsigned)index);
    assert(du_list_hit(list,label.x+label.w/2,label.y+label.h/2)==index);
    activate(LINEUP);
    for (unsigned i=0;i<app.model.count;i++) assert(!(app.model.entries[i].icon_x%76) && !(app.model.entries[i].icon_y%68));
    view_pick(LINEUP); /* mouse path */
    assert(!files_navigate(&app,"/system")); assert(fm_folder_view(&app.navigation,app.model.path,0)->auto_arrange);
    assert(!files_navigate(&app,"/Documents")); assert(!fm_folder_view(&app.navigation,app.model.path,0)->auto_arrange);
    for (int k=0;k<4;k++) { activate(ARRANGE); key(DU_KEY_DOWN); for (int j=0;j<k;j++) key(DU_KEY_DOWN); key(DU_KEY_ENTER); assert(app.model.sort==(unsigned)k); }
    activate(ARRANGE); key(DU_KEY_UP); key(DU_KEY_ENTER); assert(fm_folder_view(&app.navigation,app.model.path,0)->auto_arrange);
    activate(DETAILS);
    index=find("one.txt"); fm_select(&app.model,(unsigned)index,0); files_update(&app); du_focus(&ui,LIST); key(DU_KEY_F2);
    assert(app.rename_index==index); du_set_text(widget(RENAME),"one.bin"); key(DU_KEY_ENTER);
    assert(ui.dialog.kind && !strcmp(ui.dialog.title,"Rename") && strstr(ui.dialog.text,"file may become unusable"));
    frame("navigation-extension-warning");
    assert(fake_lookup("/Documents/one.txt")>=0 && fake_lookup("/Documents/one.bin")<0);
    dialog_pick(1); assert(fake_lookup("/Documents/one.txt")>=0);
    du_focus(&ui,LIST); key(DU_KEY_F2); du_set_text(widget(RENAME),"one.bin"); key(DU_KEY_ENTER); key(DU_KEY_ESC);
    assert(fake_lookup("/Documents/one.txt")>=0);
    du_focus(&ui,LIST); key(DU_KEY_F2); du_set_text(widget(RENAME),"one.bin"); key(DU_KEY_ENTER); dialog_pick(0);
    files_test_wait(&app); assert(fake_lookup("/Documents/one.bin")>=0 && !widget(FILES_UNDO)->disabled);
    press_widget(FILES_UNDO,0); job_wait(); assert(fake_lookup("/Documents/one.txt")>=0 && widget(FILES_UNDO)->disabled);
    /* Case-only extension changes and hidden known extensions do not prompt. */
    index=find("one.txt"); fm_select(&app.model,(unsigned)index,0); files_update(&app); du_focus(&ui,LIST); key(DU_KEY_F2);
    du_set_text(widget(RENAME),"one.TXT"); key(DU_KEY_ENTER); assert(!ui.dialog.kind);
    app.model.hide_extensions=1; files_update(&app); du_focus(&ui,LIST); key(DU_KEY_F2);
    du_set_text(widget(RENAME),"one.bin"); key(DU_KEY_ENTER); assert(!ui.dialog.kind);
    du_focus(&ui,LIST); chord(DU_KEY_LCTRL,0x2c); job_wait(); assert(fake_lookup("/Documents/one.txt")>=0);
    index=find("one.TXT"); assert(index>=0); fm_select(&app.model,(unsigned)index,0); files_update(&app);
    du_focus(&ui,LIST); key(DU_KEY_F2); assert(app.rename_index>=0);
    edit_address("C:\\Documents\\Alpha"); key(DU_KEY_ENTER);
    assert(app.rename_index<0 && !strcmp(app.model.path,"/Documents/Alpha"));
    key(DU_KEY_BACKSPACE);
    activate(ICONS); view_pick(ARRANGE); popup_pick(AUTO);
    assert(!fm_folder_view(&app.navigation,app.model.path,0)->auto_arrange);
    activate(DETAILS);
    widget(LIST)->columns[1].width=153;
    struct du_event resized_event={.type=DU_EV_CHANGE,.id=LIST,.index=1}; raw_event(&ui,&resized_event,&app);
    /* fx-explorerperf: the close does not wait for the window's record (history, addresses, views): the window
     * goes at once and files_destroy writes the record, behind, after it has left the screen. */
    app.close=close_app; assert(app.navigation_dirty && files_close_request(&app) && !closed);
    files_destroy(&app); start("/Documents"); assert(widget(LIST)->columns[0].width==fit);
    assert(widget(LIST)->columns[1].width==153 && !fm_folder_view(&app.navigation,app.model.path,0)->auto_arrange);
    assert(app.navigation.count && !strcmp(app.navigation.addresses[0],"/Documents"));
    files_destroy(&app); fake_assert_clean();
    puts("PASS navigation UI: mouse/keyboard history and cursor jumps, Backspace, F4/address arrow, completion typing/arrows/Enter/Esc, divider drag/double-click, per-folder widths/reopen, Arrange/Auto/Line Up/manual placement, extension Yes/No, toolbar Undo and disabled state");
}
/* fx-menuhold (beta-img10 759ddcbe): Files started on a folder that does not exist (the desktop's Pictures
 * icon named the profile's missing Documents/Pictures) reported "Cannot open the folder" and then stood on an
 * empty C:\ it had never read. It keeps the error and lists C:\. */
static void missing_start_tests(void)
{
    fake_image_tree();
    start("/Windows/Profiles/u000003e8/Documents/Pictures");
    assert(du_dialog_id(&ui) && !app.reading && app.listed);
    assert(!strcmp(app.model.path,"/") && app.model.count>0);
    unsigned listed=app.model.count;
    files_destroy(&app); start("/"); assert(!du_dialog_id(&ui) && app.model.count==listed);
    files_destroy(&app); fake_assert_clean();
    puts("PASS missing start folder: the error is shown and C:\\ is listed");
    /* fx-deskbasics: the same folder in a profile session is one of the
     * session's standard folders. Files asks to recreate it (No keeps C:\,
     * Yes makes the profile's whole standard set and opens the folder). */
    const char *root="/Windows/Profiles/u000003e8";
    if (fake_lookup("/Windows")<0) assert(fake_create("/Windows",FM_DIR)>=0);
    if (fake_lookup("/Windows/Profiles")<0) assert(fake_create("/Windows/Profiles",FM_DIR)>=0);
    assert(fake_create(root,FM_DIR)>=0);
    assert(!setenv("USERPROFILE",root,1));
    start("/Windows/Profiles/u000003e8/Documents/Pictures");
    assert(du_dialog_id(&ui)==220 && strstr(ui.dialog.text,"Pictures") && strstr(ui.dialog.text,"create it again"));
    dialog_pick(1); files_test_wait(&app); assert(!du_dialog_id(&ui) && !strcmp(app.model.path,"/") && fake_lookup("/Windows/Profiles/u000003e8/Documents")<0);
    files_destroy(&app);
    start("/Windows/Profiles/u000003e8/Documents/Pictures");
    assert(du_dialog_id(&ui)==220); dialog_pick(0); files_test_wait(&app);
    assert(!du_dialog_id(&ui) && !strcmp(app.model.path,"/Windows/Profiles/u000003e8/Documents/Pictures"));
    static const char *const made[]={"Documents","Documents/Desktop","Documents/Music","Documents/Videos","Start Menu/Programs/StartUp","Recent","SendTo"};
    for (unsigned i=0;i<sizeof(made)/sizeof(*made);i++) {
        char path[FM_PATH]; snprintf(path,sizeof(path),"%s/%s",root,made[i]); assert(fake_lookup(path)>=0);
    }
    files_destroy(&app);
    /* Any other missing folder keeps the plain error (no offer to create it). */
    start("/Windows/Profiles/u000003e8/Documents/Elsewhere");
    assert(du_dialog_id(&ui) && du_dialog_id(&ui)!=220 && !strcmp(app.model.path,"/"));
    files_destroy(&app); assert(!unsetenv("USERPROFILE")); fake_assert_clean();
    puts("PASS fx-deskbasics missing profile folder: Windows 98 question, No keeps C:\\, Yes recreates the standard set and opens it");
}
enum { TREE=105,PLACES=103,STATUS=108,TOOLBARS=381,STATUS_BAR=382,
       BAR_NONE=383,BAR_FOLDERS=384,STANDARD_BAR=385,ADDRESS_BAR=386,
       EXPLORE=387,PRESENT_OPEN=388,EXPLORE_SELECTION=389,
       FAVORITE_ADD=700,FAVORITE_ORGANIZE=701,FAVORITE_FOLDER=702,FAVORITE_REFRESH=703,FAVORITE_BASE=720 };
static void settle(void) { files_test_wait(&app); }
static void pick(int id) { activate(id); settle(); }
/* fx-bc-fm1: Add to Favorites asks for the name first (Windows 98 Add Favorite). */
enum { D_FAVORITE=230 };
static void favorite_confirm(void) { assert(du_dialog_id(&ui)==D_FAVORITE); dialog_pick(0); settle(); }
static void add_favorite(void) { pick(FAVORITE_ADD); favorite_confirm(); }
static void start_mode(const char *path,const char *mode)
{
    memset(&app,0,sizeof(app)); app.shell_open=shell_open;
    app.presentation=files_presentation_argument(mode);
    du_init(&ui,pixels,760,520); assert(!files_setup(&app,&ui,&fake_vfs,path));
}
static void presentation_tests(void)
{
    fake_image_tree(); fake_create("/Documents/Child",FM_DIR); start_mode("/Documents","--open");
    assert(widget(TREE)->hidden && widget(PLACES)->hidden && widget(LIST)->box.x==0);
    assert(files_presentation_argument("--explore")==2 && !files_presentation_argument("--invalid"));
    frame("surface-open");
    fm_select(&app.model,(unsigned)find("Child"),0); pick(EXPLORE_SELECTION);
    assert(!widget(TREE)->hidden && !strcmp(app.model.path,"/Documents/Child"));
    assert(!files_navigate(&app,"/Documents")); fm_select(&app.model,(unsigned)find("Child"),0); pick(10);
    assert(widget(TREE)->hidden && !strcmp(app.model.path,"/Documents/Child"));
    assert(!files_navigate(&app,"/Documents"));
    pick(EXPLORE); assert(!widget(TREE)->hidden && widget(LIST)->box.x>0);
    du_focus(&ui,TREE); key(0x40); assert(du_focused(&ui)==ADDRESS);
    key(0x40); assert(du_focused(&ui)==LIST);
    chord(DU_KEY_LSHIFT,0x40); assert(du_focused(&ui)==ADDRESS);
    du_focus(&ui,TREE); pick(BAR_NONE); assert(du_focused(&ui)==LIST);
    key(0x40); assert(du_focused(&ui)==ADDRESS);
    pick(STANDARD_BAR); pick(ADDRESS_BAR); pick(STATUS_BAR);
    assert(widget(ADDRESS)->hidden && widget(STATUS)->hidden && widget(BACK)->hidden);
    assert(du_focused(&ui)==LIST); key(0x40); assert(du_focused(&ui)==LIST);
    assert(widget(LIST)->box.y==22 && widget(LIST)->box.h==497);
    frame("surface-hidden-bars"); files_destroy(&app);
    start_mode("/Documents","");
    assert(app.navigation.hidden==15 && widget(TREE)->hidden && widget(ADDRESS)->hidden);
    files_destroy(&app); start_mode("/Documents","--explore");
    assert(!widget(TREE)->hidden && widget(ADDRESS)->hidden && widget(STATUS)->hidden);
    pick(STANDARD_BAR); pick(ADDRESS_BAR); pick(STATUS_BAR);
    assert(!widget(BACK)->hidden && !widget(ADDRESS)->hidden && !widget(STATUS)->hidden);
    activate(380); frame("surface-explorer-bar"); key(DU_KEY_ESC);
    frame("surface-explore"); files_destroy(&app); fake_assert_clean();
    puts("PASS surface presentation: launch Open/Explore, visibility/reopen persistence, F6 and Shift+F6 skip hidden panes");
}
static int node(const char *path)
{ for (unsigned i=0;i<app.tree_count;i++) if (!strcmp(app.tree[i].path,path)) return (int)i; return -1; }
static void tree_focus(const char *path)
{ int i=node(path); assert(i>=0); widget(TREE)->active=(unsigned)i; du_focus(&ui,TREE); }
static pthread_mutex_t block_lock=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t block_cond=PTHREAD_COND_INITIALIZER;
static int block_once,block_entered,block_release;
static char block_path[FM_PATH]="/Documents/Deep";
static int blocking_list(void *ctx,const char *path,unsigned flags,fm_emit emit,void *arg)
{
    pthread_mutex_lock(&block_lock);
    if (block_once && !strcmp(path,block_path)) {
        block_once=0; block_entered=1; pthread_cond_broadcast(&block_cond);
        while (!block_release) pthread_cond_wait(&block_cond,&block_lock);
    }
    pthread_mutex_unlock(&block_lock);
    if (!strcmp(path,"/Documents/Wide")) {
        struct fm_meta directory={.type=FM_DIR};
        for (unsigned i=0;i<400;i++) { char name[32]; snprintf(name,sizeof(name),"Folder%03u",i); int r=emit(name,&directory,arg); if (r) return r; }
        return 0;
    }
    if (!strncmp(path,"/Documents/Wide/",16)) return 0;
    return fake_vfs.list(ctx,path,flags,emit,arg);
}
static void raw_key(unsigned code)
{
    struct ciuki_input_event e={.type=CIUKI_INPUT_KEY,.code=code,.value=1,.monotonic_ns=++clock_ns};
    du_input(&ui,&e); e.value=0; du_input(&ui,&e);
}
static void block_arm(const char *path)
{
    pthread_mutex_lock(&block_lock); strcpy(block_path,path);
    block_once=1; block_entered=block_release=0; pthread_mutex_unlock(&block_lock);
}
static void block_wait(void)
{
    pthread_mutex_lock(&block_lock);
    struct timespec deadline={.tv_sec=time(NULL)+5};
    while (!block_entered) assert(!pthread_cond_timedwait(&block_cond,&block_lock,&deadline));
    pthread_mutex_unlock(&block_lock);
}
static void unblock(void)
{
    pthread_mutex_lock(&block_lock); block_release=1;
    pthread_cond_broadcast(&block_cond); pthread_mutex_unlock(&block_lock);
}
static void favorites_during_navigation_test(void)
{
    const int commands[]={FAVORITE_REFRESH,FAVORITE_ADD,FAVORITE_ORGANIZE,FAVORITE_FOLDER,FAVORITE_BASE+1};
    for (unsigned i=0;i<sizeof(commands)/sizeof(*commands);i++) {
        fake_image_tree(); fake_create("/Documents/Deep",FM_DIR);
        fake_file("/Documents/Deep/usable.txt",5,0);
        struct fm_vfs blocked=fake_vfs; blocked.list=blocking_list;
        memset(&app,0,sizeof(app)); du_init(&ui,pixels,760,520);
        assert(!files_setup(&app,&ui,&blocked,"/Documents"));
        add_favorite(); assert(app.favorite_count==1);
        assert(!files_navigate(&app,"/system"));
        if (commands[i]==FAVORITE_BASE+1) { add_favorite(); assert(app.favorite_count==2); }
        char favorite[FM_PATH],chosen_target[FM_PATH]=""; strcpy(favorite,app.favorite_paths[0]);
        if (commands[i]==FAVORITE_BASE+1) {
            struct desk_launch_record record; char *argv[3];
            assert(fm_launch_resolve(&fake_vfs,app.favorite_paths[1],"open",&record)==1);
            assert(fm_launch_arguments(record.arguments,argv,3)==1); strcpy(chosen_target,argv[0]);
        }
        block_arm("/Documents/Deep"); assert(!raw_navigate(&app,"/Documents/Deep")); block_wait();
        assert(app.loading && app.reading);
        struct du_event action={.type=DU_EV_ACTIVATE,.id=commands[i]};
        raw_event(&ui,&action,&app); /* No waiting helper while the worker is blocked. */
        if (commands[i]==FAVORITE_REFRESH || commands[i]==FAVORITE_BASE+1)
            assert(!fake_vfs.unlink(fake_vfs.ctx,favorite));
        unblock(); settle();
        if (commands[i]==FAVORITE_ADD) favorite_confirm();
        /* fx-bc-fm1 round 2: Organize Favorites is the Windows 98 dialog. */
        if (commands[i]==FAVORITE_ORGANIZE) { assert(du_dialog_id(&ui)==231 && app.organize); key(DU_KEY_ESC); settle(); assert(!app.organize); }
        if (app.loading || app.reading || du_dialog_id(&ui))
            fprintf(stderr,"blocked Favorites command=%d loading=%d reading=%d dialog=%d path=%s: %s\n",
                commands[i],app.loading,app.reading,du_dialog_id(&ui),app.model.path,ui.dialog.text);
        assert(!app.loading && !app.reading && !du_dialog_id(&ui));
        assert(!widget(LIST)->disabled && widget(LIST)->count==app.model.count);
        if (commands[i]==FAVORITE_REFRESH || commands[i]==FAVORITE_ADD) {
            assert(!strcmp(app.model.path,"/Documents/Deep"));
            assert(app.favorite_count==(commands[i]==FAVORITE_ADD?2u:0u));
            int at=find("usable.txt"); assert(at>=0); fm_select(&app.model,(unsigned)at,0); pick(5);
            assert(app.model.clipboard_count==1 && !strcmp(app.model.clipboard[0],"/Documents/Deep/usable.txt"));
        } else if (commands[i]==FAVORITE_BASE+1) {
            /* Removing the earlier link changes the menu index at publication. */
            assert(app.favorite_count==1 && !strcmp(app.model.path,chosen_target));
        } else if (commands[i]==FAVORITE_ORGANIZE) {
            assert(!strcmp(app.model.path,"/Documents/Deep"));
        } else {
            char root[FM_PATH]; sh_favorites_path(root,sizeof(root)); assert(!strcmp(app.model.path,root));
        }
        files_destroy(&app); fake_assert_clean();
    }
    puts("PASS Favorites during blocked navigation: Refresh/Add/Organize/Open Folder/Open, stable link identity, usable contents and Copy");
}
/* filesperf: a folder the window left is shown at once when it is visited again (no Loading state)
 * while the worker re-reads it; changes merge by name, a selection made meanwhile stays, and a folder
 * that vanished sends the window to its parent. */
static void folder_cache_test(void)
{
    fake_image_tree(); fake_create("/Documents/Deep",FM_DIR);
    fake_file("/Documents/Deep/a.txt",5,1); fake_file("/Documents/Deep/b.txt",6,2);
    struct fm_vfs blocked=fake_vfs; blocked.list=blocking_list;
    memset(&app,0,sizeof(app)); du_init(&ui,pixels,760,520); app.shell_open=shell_open;
    assert(!files_setup(&app,&ui,&blocked,"/Documents"));
    assert(app.folder_cache_on);
    assert(!files_navigate(&app,"/Documents/Deep")); assert(app.model.count==2 && !app.loading);
    assert(!files_navigate(&app,"/Documents")); assert(!files_navigate(&app,"/system"));
    /* Back to /Documents: from the cache, no Loading state, then merged. */
    fake_file("/Documents/new-while-away.txt",9,3);
    block_arm("/Documents");
    struct du_event back={.type=DU_EV_ACTIVATE,.id=BACK};
    raw_event(&ui,&back,&app); block_wait();
    assert(!app.loading && app.reading && !strcmp(app.model.path,"/Documents"));
    unsigned before=app.model.count; assert(before && widget(LIST)->count==before && !widget(LIST)->disabled);
    assert(find("new-while-away.txt")<0);                       /* the kept (old) listing */
    int at=find("one.txt"); if (at<0) at=0;
    char chosen[FM_NAME]; snprintf(chosen,sizeof(chosen),"%s",app.model.entries[at].name);
    fm_select(&app.model,(unsigned)at,0); files_update(&app);   /* the user clicks a row before the read ends */
    unblock(); settle();
    assert(!app.reading && app.model.count==before+1 && find("new-while-away.txt")>=0);
    int still=find(chosen); assert(still>=0 && app.model.entries[still].selected);
    assert(app.model.history_at+1<app.model.history_count);   /* Back kept Forward available */
    /* A folder click into a kept folder: shown at once. */
    block_arm("/Documents/Deep");
    assert(!raw_navigate(&app,"/Documents/Deep")); block_wait();
    assert(!app.loading && app.reading && !strcmp(app.model.path,"/Documents/Deep") && app.model.count==2);
    unblock(); settle(); assert(app.model.count==2 && !app.reading);
    /* The kept folder disappears while the window is elsewhere: the revalidation fails and the window goes up. */
    assert(!files_navigate(&app,"/system"));
    assert(!fake_vfs.unlink(fake_vfs.ctx,"/Documents/Deep/a.txt")); assert(!fake_vfs.unlink(fake_vfs.ctx,"/Documents/Deep/b.txt"));
    assert(!fake_vfs.rmdir(fake_vfs.ctx,"/Documents/Deep"));
    assert(!raw_navigate(&app,"/Documents/Deep")); settle();
    /* filesperf2: Windows 98's "Cannot find the file '...' (or one of its components)." */
    assert(du_dialog_id(&ui) && !app.reading && !app.loading && strstr(ui.dialog.text,"Cannot find the file 'C:\\Documents\\Deep'"));
    key(DU_KEY_ENTER); settle();
    assert(strcmp(app.model.path,"/Documents/Deep") && !app.loading);
    files_destroy(&app); fake_assert_clean();
    puts("PASS folder cache: kept listing shown at once on Back and on a folder click, merged by name with the selection kept, vanished folder goes up");
}
/* filesperf2 (lead decision 3): an item of the listing on screen that another program removed. Opening
 * it gives Windows 98's "Cannot find the file" message and reads the folder again; nothing is checked on
 * the UI thread (the file through its launch's ENOENT, the folder through the worker's read). */
static void open_item(unsigned index) { du_focus(&ui,LIST); fm_select(&app.model,index,0); app.model.active=index; files_update(&app); key(DU_KEY_ENTER); }
static void missing_item_test(void)
{
    fake_image_tree(); fake_create("/Documents/Gone",FM_DIR); fake_file("/Documents/gone.txt",5,1);
    memset(&app,0,sizeof(app)); du_init(&ui,pixels,760,520); app.shell_open=shell_open;
    assert(!files_setup(&app,&ui,&fake_vfs,"/Documents")); settle();
    int file=find("gone.txt"); assert(file>=0 && find("Gone")>=0);
    assert(!fake_vfs.unlink(fake_vfs.ctx,"/Documents/gone.txt"));
    int before=opened; open_item((unsigned)file);
    assert(opened==before+1 && !strcmp(opened_path,"/Documents/gone.txt") && !du_dialog_id(&ui));
    files_launch_failed(&app,ENOENT);   /* the desktop's DESK_TASK_RESULT for the launch */
    assert(du_dialog_id(&ui) && !strcmp(ui.dialog.title,"gone.txt") &&
           strstr(ui.dialog.text,"Cannot find the file 'C:\\Documents\\gone.txt' (or one of its components).") && app.reading);
    key(DU_KEY_ENTER); settle();
    assert(!du_dialog_id(&ui) && !strcmp(app.model.path,"/Documents") && find("gone.txt")<0 && find("Gone")>=0);
    /* Another program's failure after a folder change is not attributed to the item. */
    assert(!files_navigate(&app,"/Documents")); settle(); files_launch_failed(&app,ENOENT);
    assert(du_dialog_id(&ui) && !strstr(ui.dialog.text,"Cannot find")); key(DU_KEY_ENTER); settle();
    /* A folder of the listing that is gone: the worker's read fails, the message names it, the listing is read again. */
    int folder=find("Gone"); assert(folder>=0);
    assert(!fake_vfs.rmdir(fake_vfs.ctx,"/Documents/Gone"));
    open_item((unsigned)folder); settle();
    assert(du_dialog_id(&ui) && !strcmp(ui.dialog.title,"Gone") && strstr(ui.dialog.text,"Cannot find the file 'C:\\Documents\\Gone'"));
    key(DU_KEY_ENTER); settle();
    assert(!du_dialog_id(&ui) && !strcmp(app.model.path,"/Documents") && find("Gone")<0 && !app.loading && !app.reading);
    files_destroy(&app); fake_assert_clean();
    puts("PASS missing item: a removed file (launch ENOENT) and a removed folder (worker read) give Windows 98's Cannot find message and read the folder again");
}
static void types_during_navigation_test(void)
{
    for (int cancel=0;cancel<2;cancel++) {
        fake_image_tree(); fake_create("/Documents/Deep",FM_DIR); fake_file("/Documents/Deep/usable.txt",5,0);
        struct fm_vfs blocked=fake_vfs; blocked.list=blocking_list;
        memset(&app,0,sizeof(app)); du_init(&ui,pixels,760,520); assert(!files_setup(&app,&ui,&blocked,"/Documents"));
        block_arm("/Documents/Deep"); assert(!raw_navigate(&app,"/Documents/Deep")); block_wait();
        struct du_event options={.type=DU_EV_ACTIVATE,.id=310}; raw_event(&ui,&options,&app);
        assert(du_dialog_id(&ui)==204 && ui.dialog.sheet); ui.dialog.items[3].active=2;
        struct du_event tab={.type=DU_EV_SELECT,.id=ui.dialog.items[3].id}; ui.dialog.changed(&ui,&tab,ui.dialog.sheet_ctx);
        assert(app.types_requested && app.reading && app.loading && !app.type_catalog);
        if (cancel) raw_key(DU_KEY_ESC);
        unblock(); settle();
        assert(!app.types_requested && !app.reading && !app.loading && !strcmp(app.model.path,"/Documents/Deep") && find("usable.txt")>=0);
        if (cancel) assert(!du_dialog_id(&ui) && !app.type_catalog);
        else { assert(app.type_catalog && strstr(ui.dialog.items[24].text,"Cannot list all registered types")); key(DU_KEY_ESC); }
        files_destroy(&app); fake_assert_clean();
    }
    puts("PASS File Types during blocked navigation: request waits without cancelling the folder, publishes after completion, Cancel discards the pending request");
}

static void expansion_tests(void)
{
    fake_image_tree(); fake_create("/Documents/Deep",FM_DIR); fake_create("/Documents/Empty",FM_DIR);
    char path[FM_PATH]="/Documents/Deep";
    for (unsigned i=0;i<40;i++) { strcat(path,"/d"); fake_create(path,FM_DIR); }
    start("/Documents"); tree_focus("/Documents/Deep"); key(0x4e);
    assert(app.tree[node("/Documents/Deep")].expanded && node("/Documents/Deep/d")>=0);
    key(0x4e); assert(app.tree[node("/Documents/Deep")].expanded); /* idempotent + */
    key(0x37); unsigned max_depth=0;
    for (unsigned i=0;i<app.tree_count;i++) if(app.tree[i].depth>max_depth) max_depth=app.tree[i].depth;
    assert(max_depth>40 && !app.tree_incomplete);
    assert(!strcmp(app.model.path,"/Documents") && du_focused(&ui)==TREE);
    frame("surface-expand-all");
    int old_split=app.split; app.split=650; ui.canvas.width=700; ui.canvas.height=470; files_layout(&app);
    assert(widget(LIST)->box.x==444); app.split=old_split; files_layout(&app); frame("surface-expansion-resize");
    ui.canvas.width=760; ui.canvas.height=520; files_layout(&app);
    tree_focus("/Documents/Deep"); key(0x4a); assert(node("/Documents/Deep/d")==-1);
    key(0x4a); assert(!app.tree[node("/Documents/Deep")].expanded); /* idempotent minus */
    tree_focus("/Documents/Empty"); key(0x37); assert(!app.tree[node("/Documents/Empty")].children);
    fake_create("/Documents/Empty/Appeared",FM_DIR); pick(25); tree_focus("/Documents/Empty"); key(0x37);
    assert(node("/Documents/Empty/Appeared")>=0);
    assert(!fake_vfs.rmdir(fake_vfs.ctx,"/Documents/Empty/Appeared")); pick(25);
    assert(node("/Documents/Empty/Appeared")==-1);
    files_destroy(&app);
    fake_create("/Documents/Wide",FM_DIR);
    memset(&app,0,sizeof(app)); du_init(&ui,pixels,760,520);
    struct fm_vfs blocked=fake_vfs; blocked.list=blocking_list;
    assert(!files_setup(&app,&ui,&blocked,"/Documents"));
    tree_focus("/Documents/Wide"); key(0x37); assert(app.tree_count>=400 && !app.tree_incomplete); key(0x4a);
    const unsigned expand[]={0x37,0x37,0x4e},cancel[]={0x4a,DU_KEY_ESC,0x4a};
    for (unsigned i=0;i<3;i++) {
        tree_focus("/Documents/Deep"); block_arm("/Documents/Deep");
        assert(!app.tree[node("/Documents/Deep")].expanded);
        raw_key(expand[i]); /* Do not wait: prove the UI stays live. */
        block_wait(); assert(app.reading);
        if (!i) frame("surface-expansion-pending");
        raw_key(cancel[i]); unblock(); settle();
        assert(!app.tree[node("/Documents/Deep")].expanded && node("/Documents/Deep/d")==-1);
        if (!i) frame("surface-cancel-expansion");
    }
    files_destroy(&app);
    memset(&app,0,sizeof(app)); du_init(&ui,pixels,760,520);
    block_arm("/Documents");
    assert(!raw_setup(&app,&ui,&blocked,"/Documents"));
    block_wait();
    struct du_event hide={.type=DU_EV_ACTIVATE,.id=BAR_NONE}; raw_event(&ui,&hide,&app);
    assert(widget(TREE)->hidden);
    unblock();
    settle(); assert(widget(TREE)->hidden && (app.navigation.hidden&FM_HIDE_TREE));
    files_destroy(&app); fake_assert_clean();
    puts("PASS surface tree: keypad +/minus/*, deep bound, empty/changing branches, asynchronous cancellation, expansion/resize redraw equivalence");
}
static int launched, launch_error;
static char launched_program[64], launched_argument[64];
static int launch_program(struct files_app *a,const char *program,char *const argv[])
{
    (void)a; launched++; snprintf(launched_program,sizeof(launched_program),"%s",program);
    snprintf(launched_argument,sizeof(launched_argument),"%s",argv[1]?argv[1]:""); return launch_error;
}
static void computer_tests(void)
{
    fake_image_tree(); start(FM_COMPUTER); app.spawn=launch_program;
    const char *const names[]={"Control Panel","Printers","Scheduled Tasks","Dial-Up Networking"};
    const char *const programs[]={"/Programs/control","/Programs/printers","/Programs/schedtask","/Programs/files"};
    /* fx-explorer: Control Panel and Printers open as folders (Windows 98
     * Explorer); Scheduled Tasks and Dial-Up Networking start their programs. */
    const char *const folders[]={FM_CONTROL,FM_PRINTERS};
    for (unsigned i=0;i<4;i++) {
        int at=find(names[i]); assert(at>=0); char path[FM_PATH]; assert(fm_entry_path(&app.model,(unsigned)at,path)==-EPERM);
        fm_select_none(&app.model); fm_select(&app.model,(unsigned)at,0); launched=0; pick(10); settle();
        if (i<2) { assert(!launched && !strcmp(app.model.path,folders[i])); assert(!files_navigate(&app,FM_COMPUTER)); settle(); continue; }
        assert(launched==1 && !strcmp(launched_program,programs[i]));
        assert(!strcmp(launched_argument,i==3?"dialup:":""));
    }
    int tasks=find("Scheduled Tasks"); fm_select_none(&app.model); fm_select(&app.model,(unsigned)tasks,0);
    launch_error=-ENOENT; pick(10); assert(du_dialog_id(&ui)); du_dialog_close(&ui); launch_error=0;
    frame("surface-computer"); pick(18); frame("surface-computer-icons"); files_destroy(&app); fake_assert_clean();
    puts("PASS surface Computer: Control Panel, Printers, Scheduled Tasks, launch failure and non-file identity");
}
static void favorites_tests(void)
{
    fake_image_tree(); fake_create("/Windows",FM_DIR); fake_create("/Windows/Profiles",FM_DIR);
    fake_create("/Windows/Profiles/alice",FM_DIR); fake_create("/Windows/Profiles/bob",FM_DIR);
    setenv("USERPROFILE","/Windows/Profiles/alice",1); start("/Documents");
    char root[FM_PATH]; sh_favorites_path(root,sizeof(root)); assert(!strcmp(root,"/Windows/Profiles/alice/Favorites"));
    struct sh_folder_snapshot *snapshot=calloc(1,sizeof(*snapshot));
    struct ciuki_settings *settings=calloc(1,sizeof(*settings)); assert(snapshot && settings);
    sh_snapshot_load(snapshot,settings); assert(!strcmp(snapshot->folders[SH_ROOT_FAVORITES],root)); free(snapshot); free(settings);
    assert(!app.favorite_count); add_favorite(); assert(app.favorite_count==1);
    assert(!strncmp(app.favorite_paths[0],root,strlen(root)));
    du_menu_open(&ui,4,1); assert(ui.menu==4); frame("surface-favorites"); du_menu_close(&ui);   /* fx-bc-fm1: index 4 (was out of range) */
    char favorite[FM_PATH]; strcpy(favorite,app.favorite_paths[0]);
    assert(!files_navigate(&app,"/system")); pick(FAVORITE_BASE); assert(!strcmp(app.model.path,"/Documents"));
    /* fx-bc-fm1 round 2: Organize Favorites is a dialog over the profile's folder. */
    pick(FAVORITE_ORGANIZE); assert(du_dialog_id(&ui)==231 && app.organize && !strcmp(ui.dialog.items[4].text,"Favorites"));
    key(DU_KEY_ESC); settle(); assert(!du_dialog_id(&ui) && !strcmp(app.model.path,"/Documents"));
    assert(!files_navigate(&app,"/system")); pick(FAVORITE_FOLDER); assert(!strcmp(app.model.path,root));
    struct desk_launch_record record={.target="/Documents/NoSuchFolder",.label="Missing",.show=1}; char broken[FM_PATH];
    assert(!fm_shortcut(&app.model,&record,broken)); pick(FAVORITE_REFRESH);
    unsigned missing=0; while (missing<app.favorite_count && strcmp(app.favorite_paths[missing],broken)) missing++;
    assert(missing<app.favorite_count); pick(FAVORITE_BASE+(int)missing); assert(du_dialog_id(&ui)); du_dialog_close(&ui);
    assert(!fake_vfs.unlink(fake_vfs.ctx,favorite)); pick(FAVORITE_BASE); assert(du_dialog_id(&ui)); du_dialog_close(&ui);
    files_destroy(&app);
    setenv("USERPROFILE","/Windows/Profiles/bob",1); start("/system"); assert(!app.favorite_count); add_favorite(); assert(app.favorite_count==1);
    assert(!strncmp(app.favorite_paths[0],"/Windows/Profiles/bob/Favorites/",30)); files_destroy(&app);
    setenv("USERPROFILE","/Windows/Profiles/alice",1); start("/Documents"); assert(app.favorite_count==1 && !strcmp(app.favorite_paths[0],broken)); files_destroy(&app);
    unsetenv("USERPROFILE"); start("/Documents"); sh_favorites_path(root,sizeof(root)); assert(!strcmp(root,SH_FAVORITES_FOLDER));
    strcpy(fake_readonly,"/Windows/Favorites"); add_favorite(); assert(du_dialog_id(&ui)); du_dialog_close(&ui); fake_readonly[0]=0;
    files_destroy(&app); fake_assert_clean();
    puts("PASS surface Favorites: shared/profile-isolated shortcuts, add/organize/open folder, missing targets/links and read-only errors");
}
static const char *supplied_description(struct files_app *a,unsigned row)
{(void)a;(void)row;return "Author: Ciuki; Subject: Field notes";}
static void gaps_mouse(void)
{
    fake_image_tree();fake_create("/Documents/Explore",FM_DIR);fake_create("/Documents/café.txt",FM_FILE);
    size_t office_bytes;unsigned char *office=office_fixture(1,&office_bytes);
    int office_node=fake_file("/Documents/summary.doc",(unsigned)office_bytes,0);assert(office_node>=0);
    memcpy(fake_nodes[office_node].data,office,office_bytes);free(office);
    start("/Documents");struct du_widget *list=widget(LIST);
    int selected_file=find("café.txt");assert(selected_file>=0);
    struct du_rect selected_box=du_list_label(list,(unsigned)selected_file);
    click(selected_box.x+4,selected_box.y+4);
    int opened_before=opened;
    struct ciuki_input_event committed={.type=CIUKI_INPUT_TEXT,.source=2,.code=0x20ac};
    du_focus(&ui,LIST);du_input(&ui,&committed);files_test_wait(&app);
    assert(opened==opened_before && !ui.dialog.kind && !strcmp(app.model.path,"/Documents"));
    int folder=find("Explore");assert(folder>=0);
    struct du_event open={.type=DU_EV_OPEN,.id=LIST,.index=folder,.modifiers=DU_SHIFT};
    files_event(&ui,&open,&app);files_test_wait(&app);
    assert(!strcmp(app.model.path,"/Documents/Explore") && !(app.navigation.hidden&FM_HIDE_TREE));
    assert(!files_navigate(&app,"/Documents"));files_test_wait(&app);
    int file=find("café.txt");assert(file>=0);
    assert(fm_find(&app.model,0xc9,ui.now)<0); /* no É prefix here */
    assert(fm_find(&app.model,'c',ui.now+2000000000ull)>=0);
    assert(fm_find(&app.model,'a',ui.now+2100000000ull)>=0);
    assert(fm_find(&app.model,'f',ui.now+2200000000ull)>=0);
    assert(fm_find(&app.model,0xe9,ui.now+2300000000ull)==file);
    app.object_description=supplied_description;
    struct du_rect box=du_list_label(list,(unsigned)file);motion(box.x+4,box.y+4);
    du_tick(&ui,ui.now+600000000ull);
    assert(ui.tip.visible && strstr(ui.tip.text,"Author: Ciuki") && strstr(ui.tip.text,"Subject: Field notes"));
    key(DU_KEY_ESC);assert(!ui.tip.visible);
    app.navigation.hidden|=FM_HIDE_INFOTIPS;motion(box.x+6,box.y+4);du_tick(&ui,ui.now+600000000ull);assert(!ui.tip.visible);
    app.navigation.hidden&=~(unsigned)FM_HIDE_INFOTIPS;app.object_description=NULL;
    int document=find("summary.doc");assert(document>=0);
    box=du_list_label(list,(unsigned)document);motion(box.x+4,box.y+4);
    for(unsigned k=0;k<2000 && !app.summary_path[0];k++) {
        du_tick(&ui,ui.now+1000000ull);struct timespec pause={.tv_nsec=1000000};nanosleep(&pause,NULL);
    }
    assert(strstr(app.summary_text,"Author: Tést") && strstr(app.summary_text,"Subject: Retro OS"));
    du_tick(&ui,ui.now+600000000ull);assert(ui.tip.visible && strstr(ui.tip.text,"Author: Tést"));
    files_destroy(&app);fake_assert_clean();
    puts("PASS fx-gaps-a Shift double-click Explore, UTF-8 find and delayed metadata infotips with supplied author/subject, hiding and option policy");
}
static void click_preference_tests(void)
{
    fake_image_tree(); fake_file("/Documents/one.txt",5,1);
    start("/Documents"); files_test_wait(&app);
    app.navigation.options|=FM_SINGLE_CLICK; app.model.single_click=1; files_update(&app);   /* fx-explorer: one click style source */
    int row=-1;
    for (unsigned i=0;i<app.model.count;i++) if (!strcmp(app.model.entries[i].name,"one.txt")) row=(int)i;
    assert(row>=0); struct du_rect r=du_list_label(widget(LIST),(unsigned)row);
    int before=opened; click(r.x+4,r.y+r.h/2);
    assert(opened==before+1 && !strcmp(opened_path,"/Documents/one.txt"));
    event(CIUKI_INPUT_KEY,DU_KEY_LCTRL,1,0); click(r.x+4,r.y+r.h/2); event(CIUKI_INPUT_KEY,DU_KEY_LCTRL,0,0);
    assert(opened==before+1); /* modified click only selects */
    motion(r.x+4,r.y+r.h/2); button(1); motion(r.x+24,r.y+r.h/2); button(0);
    assert(opened==before+1); /* a drag is never a single-click open */
    app.navigation.options&=~(unsigned)FM_SINGLE_CLICK; app.model.single_click=0; files_update(&app); ui.last_click_widget=-1;
    click(r.x+4,r.y+r.h/2); assert(opened==before+1);
    files_destroy(&app);
    fake_image_tree(); fake_create("/Documents/Sub",FM_DIR); start("/Documents"); files_test_wait(&app);
    app.model.separate_windows=1;
    for (unsigned i=0;i<app.model.count;i++) if (!strcmp(app.model.entries[i].name,"Sub")) fm_select(&app.model,i,0);
    files_update(&app); du_focus(&ui,LIST); before=opened; key(DU_KEY_ENTER);
    assert(opened==before+1 && !strcmp(opened_path,"/Documents/Sub") && !strcmp(app.model.path,"/Documents"));
    files_destroy(&app);
    puts("PASS S28/S29: raw single-click open, modifier and drag preservation, classic click, separate-window keyboard open");
}
int main(int argc,char **argv) {
    setvbuf(stdout,NULL,_IONBF,0); frame_dir=argc>1?argv[1]:NULL;
    gaps_mouse();
    const char *regression=getenv("CIUKI_RFIX_CASE");
    if (regression && !strcmp(regression,"files-text")) return 0;
    model_tests(); ui_tests(); missing_start_tests(); presentation_tests(); expansion_tests(); favorites_during_navigation_test(); computer_tests(); favorites_tests(); types_during_navigation_test(); click_preference_tests(); folder_cache_test(); missing_item_test(); return 0;
}
