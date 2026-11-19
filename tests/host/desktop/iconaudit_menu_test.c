/* fx-iconaudit: the real Start menu (the All Users Programs tree the first
 * logon seeds, scanned by the production folder snapshot) at 1024x768: Start,
 * Programs, Accessories, Communications, Entertainment, System Tools, Games,
 * Developer and Settings with every Control Panel category. Every open menu
 * is written as a frame and listed (menu, label, icon, subject) so that
 * test_iconaudit.py fails when two different programs share an icon.
 * argv: portrait.xrgb, frame directory, seed directory, language, then the
 * image's /Programs names. SPDX-License-Identifier: MIT */
#include "fake.h"
#include "../../../apps/libdeskui/deskui.h"
#undef _SC_ARG_MAX   /* the host's unistd.h follows (customize_io.h), as pwst_menu_test.c */
#undef _SC_OPEN_MAX
#undef _SC_PAGESIZE
#undef _SC_THREAD_KEYS_MAX
#undef _SC_THREAD_STACK_MIN
#include "../../../apps/desktop/start_layout.h"
#include "../../../apps/desktop/disk_tools_io.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct desktop d;
static uint32_t portrait[256*256];
static size_t bytes;
static const char *directory, *language;

/* The production binding (desktop.c store_icon): object or Tango name -> the system store. */
static const uint32_t *store_icon(const char *object, unsigned size) { return du_icon_argb(du_icon_name(object),size); }
static void full(void)
{
    d.v3_cursor_hidden=1;
    desk_composite(&d,(struct desk_box){0,0,d.width,d.height}); d.frame_valid=1;
}
static void parity(void)
{
    d.v3_cursor_hidden=1; fake_presents=0; assert(!desk_redraw(&d));
    uint32_t *copy=malloc(bytes); assert(copy); memcpy(copy,d.pixels,bytes);
    full();
    assert(!memcmp(copy,d.pixels,bytes)); free(copy); d.damage.count=0; d.cursor_dirty=0;
}
static void point(int x, int y)
{
    struct ciuki_input_event e={.type=CIUKI_INPUT_MOTION,.value=x-d.mouse_x,.value2=y-d.mouse_y};
    desk_input(&d,&e);
}
static void press(int button)
{
    struct ciuki_input_event e={.type=CIUKI_INPUT_BUTTON,.code=button,.value=1};
    desk_input(&d,&e); e.value=0; desk_input(&d,&e);
}
static void hover_item(int level, int k)
{
    struct desk_box b=d.sh.menus[level].box;
    for (int y=b.y;y<b.y+b.h;y++) { point(b.x+b.w/2,y); if (d.sh.menus[level].hot==k) return; }
    assert(!"menu item not reachable");
}
static int find_label(int level, const char *label)
{
    for (int k=0;k<d.sh.menus[level].count;k++) if (!strcmp(d.sh.menus[level].items[k].label,label)) return k;
    return -1;
}
/* Open the submenu of item k of level; a right click opens submenus only (fx-w98audit). */
static void open_sub(int level, int k)
{
    assert(k>=0 && d.sh.menus[level].items[k].action==SH_ACT_SUBMENU);
    hover_item(level,k);
    if (!(d.sh.levels==level+2 && d.sh.menus[level+1].kind==d.sh.menus[level].items[k].arg)) press(CIUKI_BUTTON_RIGHT);
    if (d.sh.levels!=level+2) fprintf(stderr,"open_sub level %d item %d '%s' kind %d: levels %d\n",level,k,
                                      d.sh.menus[level].items[k].label,d.sh.menus[level].items[k].arg,d.sh.levels);
    assert(d.sh.levels==level+2);
}
/* The subject of a menu row: what it starts, independent of its label and language. */
static void subject(const struct sh_item *it, char *out, size_t size)
{
    const struct sh_folder_snapshot *s=d.sh.custom;
    switch (it->action) {
    case SH_ACT_SUBMENU: snprintf(out,size,"submenu"); return;
    case SH_ACT_LAUNCH: snprintf(out,size,"program:%s",it->arg>=0 && (unsigned)it->arg<d.program_count ? d.programs[it->arg].name : "?"); return;
    case SH_ACT_DISK_TOOL: snprintf(out,size,"tool:%s",fm_disk_tools[it->arg].name); return;
    case SH_ACT_TASKMAN: snprintf(out,size,"program:tasks"); return;
    case SH_ACT_HELP: snprintf(out,size,"program:help"); return;
    case SH_ACT_CONTROL:
        if (!it->arg) { snprintf(out,size,"program:control"); return; }
        for (unsigned k=0;k<CP_APPLETS;k++) if (cp_applets[k].page+1==it->arg) { snprintf(out,size,"applet:%s",cp_applets[k].name); return; }
        snprintf(out,size,"control:%d",it->arg); return;
    case SH_ACT_SHELL_ITEM:
        if (s && it->arg>=0 && (unsigned)it->arg<s->count) {
            const struct sh_folder_item *e=&s->entries[it->arg];
            if (e->icon[0]) { snprintf(out,size,"%s",e->icon); return; }
            snprintf(out,size,"path:%s",e->path); return;
        }
        break;
    default: break;
    }
    snprintf(out,size,"action:%d:%d",it->action,it->arg);
}
static void dump(const char *menu)
{
    char path[1024];
    snprintf(path,sizeof(path),"%s/iconaudit-%s-%ux%u-%s.xrgb",directory,language,d.width,d.height,menu);
    FILE *f=fopen(path,"wb"); assert(f && fwrite(d.pixels,1,bytes,f)==bytes && !fclose(f));
    const struct sh_menu *m=&d.sh.menus[d.sh.levels-1];
    for (int k=0;k<m->count;k++) {
        const struct sh_item *it=&m->items[k];
        if (it->flags&SH_ITEM_SEPARATOR) continue;
        char what[300]; subject(it,what,sizeof(what));
        printf("ITEM\t%s\t%s\t%s\t%s\n",menu,it->label,it->icon ? it->icon : "-",what);
    }
}
static void close_all(void)
{
    if (d.sh.levels) desk_menu_close(&d);
    full(); d.damage.count=0;
}
static void start_menu(void)
{
    struct desk_box b=desk_start_button(&d);
    point(b.x+b.w/2,b.y+b.h/2); press(CIUKI_BUTTON_LEFT);
    assert(d.sh.levels==1 && d.sh.menus[0].kind==SH_MENU_START);
}
static int submenu_kind(int level, int kind)
{
    for (int k=0;k<d.sh.menus[level].count;k++)
        if (d.sh.menus[level].items[k].action==SH_ACT_SUBMENU && d.sh.menus[level].items[k].arg==kind) return k;
    return -1;
}
/* Programs > group (> subgroup): the seeded folder by its shown (translated) name. */
static void programs_path(const char *const *labels, unsigned count, const char *name)
{
    start_menu();
    open_sub(0,submenu_kind(0,SH_MENU_PROGRAMS));
    for (unsigned k=0;k<count;k++) open_sub((int)k+1,find_label((int)k+1,labels[k]));
    parity(); dump(name); close_all();
}

int main(int argc, char **argv)
{
    assert(argc>=6);
    FILE *f=fopen(argv[1],"rb"); assert(f && fread(portrait,4,256*256,f)==256*256 && !fclose(f));
    directory=argv[2]; language=argv[4];
    fake_reset(); desk_init(&d,&fake_ops,1024,768);
    d.portrait=portrait; d.icon=store_icon; d.v3_cursor_hidden=1; desk_shell_enable(&d);
    strcpy(d.sh.cfg.theme,desk_theme_at(0)->name); desk_shell_apply(&d);
    d.realtime_second=12*3600; d.sh.cfg.clock_24h=1;
    bytes=(size_t)d.width*d.height*4;
    d.pixels=calloc((size_t)d.width*d.height,4); assert(d.pixels);
    for (int k=5;k<argc && d.program_count<DESK_MENU_MAX;k++) {
        struct desk_program *p=&d.programs[d.program_count++];
        snprintf(p->name,sizeof(p->name),"%s",argv[k]); snprintf(p->path,sizeof(p->path),"/Programs/%s",argv[k]);
    }
    /* The first logon's seed, into a host folder, then the production scan. */
    char start[CFG_PATH_MAX],programs[CFG_PATH_MAX];
    assert(!sh_join(start,sizeof(start),argv[3],"Start Menu") && !sh_join(programs,sizeof(programs),start,"Programs"));
    assert(!sh_layout_seed(programs,d.programs,d.program_count));
    assert(!sh_disk_tools_seed(programs));
    struct sh_folder_snapshot *s=calloc(1,sizeof(*s)); assert(s);
    s->native_seeded=1; s->folders_count=SH_ROOTS;
    strcpy(s->folders[SH_ROOT_START],start); strcpy(s->folders[SH_ROOT_PROGRAMS],programs);
    for (unsigned k=0;k<s->folders_count;k++) sh_folder_scan(s,k);
    assert(!s->truncated);
    d.sh.custom=s;
    full(); d.damage.count=0;

    start_menu(); parity(); dump("start"); close_all();
    programs_path(NULL,0,"programs");
    const char *accessories=_("Accessories");
    programs_path((const char *[]){accessories},1,"accessories");
    programs_path((const char *[]){accessories,_("Communications")},2,"communications");
    programs_path((const char *[]){accessories,_("Entertainment")},2,"entertainment");
    programs_path((const char *[]){accessories,_("System Tools")},2,"system-tools");
    programs_path((const char *[]){_("Games")},1,"games");
    programs_path((const char *[]){_("Games"),_("Classic Games")},2,"classic-games");
    programs_path((const char *[]){_("Developer")},1,"developer");
    /* Settings and its Control Panel categories: every applet the shell lists. */
    start_menu(); open_sub(0,submenu_kind(0,SH_MENU_SETTINGS)); parity(); dump("settings"); close_all();
    for (int c=0;c<CP_CATEGORIES;c++) {
        start_menu(); open_sub(0,submenu_kind(0,SH_MENU_SETTINGS));
        open_sub(1,submenu_kind(1,SH_MENU_SETTINGS_CATEGORY+c));
        char name[32]; snprintf(name,sizeof(name),"control-panel-%d",c);
        parity(); dump(name); close_all();
    }
    free(d.sh.custom); d.sh.custom=NULL; free(d.pixels);
    puts("PASS fx-iconaudit menus");
    return 0;
}
