/* fx-iconaudit: the real Start menu (the All Users Programs tree the first
 * logon seeds, scanned by the production folder snapshot) at 1024x768: Start,
 * Programs, Accessories, Communications, Entertainment, System Tools, Games,
 * Developer and Settings with every Control Panel category. Every open menu
 * is written as a frame and listed (menu, label, icon, subject) so that
 * test_iconaudit.py fails when two different programs share an icon.
 * fx-areafix1: then every menu reachable from Start goes through the
 * production census (shell.c desk_shell_areatest_menu, the rows the trial
 * self-test's shell.menu check reads) and the shared rule of
 * apps/areatest/model.c at_menu_census_row, one CENSUS line per row.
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
#include "../../../apps/areatest/model.h"
#include <assert.h>
#include <dirent.h>
#include <strings.h>
#include <sys/stat.h>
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
    /* fx-integfix11: pixel destination, unscaled MouseKeys motion (fx-mouseaccel scales relative hardware counts). */
    struct ciuki_input_event e={.type=CIUKI_INPUT_MOTION,.source=DESK_ACCESS_SOURCE,.value=x-d.mouse_x,.value2=y-d.mouse_y};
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

/* fx-areafix1: a G20 profile's "netshare" and "recorder" shortcuts (named after the program) leave
 * Developer once; a user's own shortcut under such a name stays. */
static void migrate_names(const char *seed)
{
    char root[CFG_PATH_MAX],developer[CFG_PATH_MAX],path[CFG_PATH_MAX];struct stat st;
    assert(!sh_join(root,sizeof(root),seed,"migrate") && !sh_join(developer,sizeof(developer),root,"Developer"));
    assert(!sh_mkdirs(developer));
    assert(!sh_shortcut_add(developer,"/Programs/netshare","netshare",NULL));
    assert(!sh_shortcut_add(developer,"/Programs/recorder","recorder",NULL));
    assert(!sh_shortcut_add(developer,"/Programs/hello","hello",NULL));   /* not a renamed program: untouched */
    assert(!sh_layout_migrate_names(root,d.programs,d.program_count));
    assert(!sh_join(path,sizeof(path),developer,"netshare.lnk") && stat(path,&st));
    assert(!sh_join(path,sizeof(path),developer,"recorder.lnk") && stat(path,&st));
    assert(!sh_join(path,sizeof(path),developer,"hello.lnk") && !stat(path,&st));
    assert(!sh_layout_path(path,root,"Accessories/Entertainment","Sound Recorder") && !stat(path,&st)); /* l10n-ignore: folder path */
    /* A user's "netshare" shortcut to something else is not the seed's. */
    assert(!sh_shortcut_add(developer,"/Programs/terminal","netshare",NULL));
    assert(!sh_layout_migrate_names(root,d.programs,d.program_count));
    assert(!sh_join(path,sizeof(path),developer,"netshare.lnk") && !stat(path,&st));
    puts("PASS fx-areafix1 G20 shortcut names migrated");
}
/* fx-areafix2: a Start Menu folder past the 28th snapshot folder is still that folder's
 * menu (its kind was read as an installed-shortcut group: trial upd12j, Quake 3 Arena
 * Demo\Extras\Help listed quake3.exe, Readme.htm and unvise32.exe). */
static void deep_folders(const char *seed)
{
    char start[CFG_PATH_MAX],programs[CFG_PATH_MAX],group[CFG_PATH_MAX],name[16],row[DESK_AT_PAYLOAD_MAX+1];
    assert(!sh_join(group,sizeof(group),seed,"deep") && !sh_join(start,sizeof(start),group,"Start Menu") &&
           !sh_join(programs,sizeof(programs),start,"Programs"));
    /* fx-startmenu: every snapshot folder filled; the groups sit in sets of
     * 48 (a folder menu lists at most SH_MENU_FOLDER_ITEMS rows). */
    unsigned sets=(SH_FOLDERS-SH_ROOTS+48)/49;
    char set[CFG_PATH_MAX];
    for (unsigned k=SH_ROOTS+sets;k<SH_FOLDERS;k++) {
        snprintf(name,sizeof(name),"Set %u",(k-SH_ROOTS-sets)/48);
        assert(!sh_join(set,sizeof(set),programs,name));
        snprintf(name,sizeof(name),"Group %03u",k);
        assert(!sh_join(group,sizeof(group),set,name) && !sh_mkdirs(group));
        snprintf(name,sizeof(name),"Tool %03u",k);
        assert(!sh_shortcut_add(group,"/Programs/terminal",name,NULL));
    }
    struct sh_folder_snapshot *s=calloc(1,sizeof(*s)),*saved=d.sh.custom; assert(s);
    s->native_seeded=1; s->folders_count=SH_ROOTS;
    strcpy(s->folders[SH_ROOT_START],start); strcpy(s->folders[SH_ROOT_PROGRAMS],programs);
    for (unsigned k=0;k<s->folders_count;k++) sh_folder_scan(s,k);
    assert(s->folders_count==SH_FOLDERS && !s->truncated && SH_MENU_FOLDER_BASE+SH_FOLDERS-1>=128);   /* the trial's collision range */
    d.sh.custom=s;
    for (unsigned f=SH_ROOTS;f<SH_FOLDERS;f++) {
        if (!strstr(s->folders[f],"/Group ")) continue;   /* a set lists its groups */
        int count=desk_shell_areatest_menu(&d,SH_MENU_FOLDER_BASE+(int)f,0,row,sizeof(row));
        if (count!=1 || strncmp(row,"Tool ",5)) fprintf(stderr,"folder %u kind %d: count %d row '%s'\n",f,SH_MENU_FOLDER_BASE+(int)f,count,row);
        assert(count==1 && !strncmp(row,"Tool ",5));
    }
    d.sh.custom=saved; free(s);
    puts("PASS fx-areafix2 every Start Menu folder is its own menu");
}
/* fx-areafix2: a program that brought its own Programs shortcut (a payload's "CiukiGram
 * Messaging" to /Programs/telegram) is not seeded again as Developer\telegram, and an
 * existing profile loses that seeded duplicate once; anything else stays. */
static void owned_shortcuts(const char *seed)
{
    char programs[CFG_PATH_MAX],developer[CFG_PATH_MAX],path[CFG_PATH_MAX];struct stat st;
    struct desk_program list[2]={{.name="telegram",.path="/Programs/telegram"},{.name="orphan",.path="/Programs/orphan"}};
    assert(!sh_join(programs,sizeof(programs),seed,"owned") && !sh_mkdirs(programs));
    assert(!sh_join(developer,sizeof(developer),programs,"Developer"));
    assert(!sh_shortcut_add(programs,"/Programs/telegram","CiukiGram Messaging",NULL));
    assert(!sh_layout_seed(programs,list,2));
    assert(!sh_join(path,sizeof(path),developer,"telegram.lnk") && stat(path,&st));
    assert(!sh_join(path,sizeof(path),developer,"orphan.lnk") && !stat(path,&st));
    /* A profile the earlier seed gave both shortcuts. */
    assert(!sh_join(programs,sizeof(programs),seed,"owned-old") && !sh_join(developer,sizeof(developer),programs,"Developer"));
    assert(!sh_mkdirs(developer));
    assert(!sh_shortcut_add(programs,"/Programs/telegram","CiukiGram Messaging",NULL));
    assert(!sh_shortcut_add(developer,"/Programs/telegram","telegram",NULL));
    assert(!sh_shortcut_add(developer,"/Programs/orphan","orphan",NULL));
    assert(!sh_layout_migrate_owned(programs,list,2));
    assert(!sh_join(path,sizeof(path),developer,"telegram.lnk") && stat(path,&st));
    assert(!sh_join(path,sizeof(path),developer,"orphan.lnk") && !stat(path,&st));
    /* A user's own shortcut with arguments is not the seed's. */
    assert(!sh_shortcut_add(developer,"/Programs/telegram","telegram","--profile=work"));
    assert(!sh_layout_migrate_owned(programs,list,2));
    assert(!sh_join(path,sizeof(path),developer,"telegram.lnk") && !stat(path,&st));
    /* The built-in Developer menu (a profile without the seeded tree) leaves it to the shortcut too. */
    assert(d.program_count<DESK_MENU_MAX);
    struct desk_program *p=&d.programs[d.program_count++]; *p=list[0];
    struct desk_link_entry *links=d.v3_links; unsigned link_count=d.v3_link_count;
    d.v3_links=calloc(DESK_LINKS,sizeof(*d.v3_links)); assert(d.v3_links);
    strcpy(d.v3_links[0].launch.target,"/Programs/telegram"); strcpy(d.v3_links[0].launch.label,"CiukiGram Messaging");
    strcpy(d.v3_links[0].source,"/WINDOWS/Start Menu/Programs/CiukiGram Messaging.lnk"); d.v3_link_count=1;
    char row[DESK_AT_PAYLOAD_MAX+1];
    int count=desk_shell_areatest_menu(&d,SH_MENU_DEVELOPER,0,row,sizeof(row));
    assert(count>0);
    for (int i=0;i<count;i++) {
        assert(desk_shell_areatest_menu(&d,SH_MENU_DEVELOPER,(unsigned)i,row,sizeof(row))==count);
        assert(strncmp(row,"telegram\t",9));
    }
    d.v3_link_count=0;
    count=desk_shell_areatest_menu(&d,SH_MENU_DEVELOPER,0,row,sizeof(row));
    int listed=0;
    for (int i=0;i<count;i++) { desk_shell_areatest_menu(&d,SH_MENU_DEVELOPER,(unsigned)i,row,sizeof(row)); listed|=!strncmp(row,"telegram\t",9); }
    assert(listed);   /* without a shortcut of its own it stays listed */
    free(d.v3_links); d.v3_links=links; d.v3_link_count=link_count; d.program_count--;
    puts("PASS fx-areafix2 a program's own shortcut is its only Start menu entry");
}
/* fx-itnames r2: the Games edition build stores "<title> (Games edition)" in each shortcut; the Start menu
 * draws the suffix in the user's language ("(edizione Giochi)" in Italian) and leaves the title and the
 * English label byte for byte as stored. A label that merely contains the words is not rewritten. */
static void games_edition_labels(void)
{
    struct desk_link_entry *links=d.v3_links; unsigned link_count=d.v3_link_count;
    d.v3_links=calloc(DESK_LINKS,sizeof(*d.v3_links)); assert(d.v3_links);
    const char *const stored[]={"Rise of the Triad (Games edition)","Games edition notes","Doom"};
    const char *const english[]={"Rise of the Triad (Games edition)","Games edition notes","Doom"};
    const char *const italian[]={"Rise of the Triad (edizione Giochi)","Games edition notes","Doom"};
    for (unsigned k=0;k<3;k++) {
        strcpy(d.v3_links[k].launch.target,"/Programs/dosbox");
        snprintf(d.v3_links[k].launch.label,sizeof(d.v3_links[k].launch.label),"%s",stored[k]);
        snprintf(d.v3_links[k].launch.arguments,sizeof(d.v3_links[k].launch.arguments),"--name=%u",k);
        snprintf(d.v3_links[k].source,sizeof(d.v3_links[k].source),"%s/Games/%s.lnk",profile_common_folder(36),stored[k]);
    }
    d.v3_link_count=3;
    const char *const *want=!strcmp(language,"it") ? italian : english;
    char row[DESK_AT_PAYLOAD_MAX+1]; int found[3]={0,0,0};
    int count=desk_shell_areatest_menu(&d,SH_MENU_GAMES,0,row,sizeof(row)); assert(count>0);
    for (int i=0;i<count;i++) {
        assert(desk_shell_areatest_menu(&d,SH_MENU_GAMES,(unsigned)i,row,sizeof(row))==count);
        char *tab=strchr(row,'\t'); assert(tab); *tab=0;
        for (unsigned k=0;k<3;k++) if (!strcmp(row,want[k])) found[k]=1;
        assert(strcmp(row,"Rise of the Triad (Games edition)") || !strcmp(language,"en"));   /* Italian never shows the English suffix */
    }
    assert(found[0] && found[1] && found[2]);
    free(d.v3_links); d.v3_links=links; d.v3_link_count=link_count;
    puts("PASS fx-itnames r2 the Games edition shortcut suffix follows the language");
}
/* shell.menu as the trial self-test runs it: Start, then every SUBMENU a row names. */
static void census(void)
{
    static const char *const verdict[]=AT_MENU_ROW_NAMES;
    static struct at_menu_census k; static int kinds[64];
    unsigned nk=1,clear_recent=0; kinds[0]=0;
    at_menu_census_init(&k);
    for (unsigned q=0;q<nk;q++) {
        char row[DESK_AT_PAYLOAD_MAX+1];
        int count=desk_shell_areatest_menu(&d,kinds[q],0,row,sizeof(row));
        assert(count>=0);
        for (int i=0;i<count;i++) {
            assert(desk_shell_areatest_menu(&d,kinds[q],(unsigned)i,row,sizeof(row))==count);
            const char *icon=strchr(row,'\t'),*action=icon ? strchr(icon+1,'\t') : NULL;
            if(kinds[q]==SH_MENU_DOCUMENTS && action && strtoul(action+1,NULL,10)==SH_ACT_CLEAR_RECENT) {
                assert(strstr(row,"\tedit-clear\t"));
                assert(!strstr(row,"\t00000000\t"));
                clear_recent++;
            }
            char shown[sizeof(row)]; snprintf(shown,sizeof(shown),"%s",row);
            int submenu=0,other=-1,v=at_menu_census_row(&k,kinds[q],row,&submenu,&other);
            assert(v!=AT_MENU_ROW_BAD);
            if (v==AT_MENU_ROW_SUBMENU) {
                int known=0;
                for (unsigned n=0;n<nk;n++) known|=kinds[n]==submenu;
                if (!known) { assert(nk<sizeof(kinds)/sizeof(*kinds)); kinds[nk++]=submenu; }
            }
            printf("CENSUS\t%d\t%s\t%s\t%s\n",kinds[q],verdict[v],shown,other>=0 ? k.items[other].label : "");
        }
    }
    assert(clear_recent==1);
    printf("CENSUS_SUMMARY menus=%u entries=%u distinct=%u duplicates=%u missing=%u generic=%u\n",nk,k.entries,k.count,k.duplicates,k.missing,k.generic);
}

/* fx-gta3: the Start menu a fresh image profile gets from the first logon's seed holds folders and
 * shortcuts only: no seed record or other bookkeeping file (a dot file there reached the owner's
 * Start menu through programs that list it). The seed record lives in the session's settings folder. */
static unsigned fresh_walk(const char *folder,unsigned depth)
{
    DIR *dir=opendir(folder); assert(dir && depth<8);
    unsigned links=0; struct dirent *de;
    while ((de=readdir(dir))) {
        if (!strcmp(de->d_name,".") || !strcmp(de->d_name,"..")) continue;
        char path[CFG_PATH_MAX]; struct stat st;
        assert(!sh_join(path,sizeof(path),folder,de->d_name) && !stat(path,&st));
        if (de->d_name[0]=='.') { fprintf(stderr,"bookkeeping entry in the Start menu: %s\n",path); assert(0); }
        if (S_ISDIR(st.st_mode)) { links+=fresh_walk(path,depth+1); continue; }
        size_t n=strlen(de->d_name);
        if (!(S_ISREG(st.st_mode) && n>4 && !strcasecmp(de->d_name+n-4,".lnk"))) { fprintf(stderr,"not a shortcut: %s\n",path); assert(0); }
        links++;
    }
    closedir(dir); return links;
}
static void fresh_start_menu(const char *start,const char *record)
{
    struct stat st; unsigned links=fresh_walk(start,0);
    assert(links>0 && !stat(record,&st) && S_ISREG(st.st_mode));
    printf("PASS fx-gta3 fresh Start menu: %u shortcuts, folders and shortcuts only, seed record outside the menu\n",links);
}

/* fx-gta3 round 2: a host folder tree as one sorted text (relative path and size per entry), to show
 * that a seeding pass changed nothing. */
static void tree_list(const char *root,const char *folder,char *out,size_t cap,unsigned depth)
{
    DIR *dir=opendir(folder); assert(dir && depth<8);
    char names[128][96]; unsigned n=0; struct dirent *de;
    while ((de=readdir(dir))) {
        if (!strcmp(de->d_name,".") || !strcmp(de->d_name,"..")) continue;
        assert(n<128 && strlen(de->d_name)<sizeof(names[0])); strcpy(names[n++],de->d_name);
    }
    closedir(dir);
    for (unsigned i=1;i<n;i++) for (unsigned j=i;j>0 && strcmp(names[j-1],names[j])>0;j--) {
        char t[96]; strcpy(t,names[j]); strcpy(names[j],names[j-1]); strcpy(names[j-1],t);
    }
    for (unsigned i=0;i<n;i++) {
        char path[CFG_PATH_MAX]; struct stat st;
        assert(!sh_join(path,sizeof(path),folder,names[i]) && !stat(path,&st));
        size_t used=strlen(out);
        int w=snprintf(out+used,cap-used,"%s %lld\n",path+strlen(root),S_ISDIR(st.st_mode) ? -1LL : (long long)st.st_size);
        assert(w>0 && (size_t)w<cap-used);
        if (S_ISDIR(st.st_mode)) tree_list(root,path,out,cap,depth+1);
    }
}
static char *tree_text(const char *root)
{ char *t=calloc(1,65536); assert(t); tree_list(root,root,t,65536,0); return t; }
/* Read-only (0555) or writable (0755) folders, recursively: a Standard or Guest session, which the
 * access policy refuses every write in SETTINGS and the All Users folders (security_policy.c). */
static void tree_mode(const char *folder,mode_t mode)
{
    DIR *dir=opendir(folder); assert(dir); struct dirent *de;
    while ((de=readdir(dir))) {
        if (!strcmp(de->d_name,".") || !strcmp(de->d_name,"..")) continue;
        char path[CFG_PATH_MAX]; struct stat st;
        assert(!sh_join(path,sizeof(path),folder,de->d_name) && !stat(path,&st));
        if (S_ISDIR(st.st_mode)) tree_mode(path,mode);
    }
    closedir(dir); assert(!chmod(folder,mode));
}
static int exists(const char *folder,const char *name)
{ char path[CFG_PATH_MAX]; struct stat st; assert(!sh_join(path,sizeof(path),folder,name)); return !stat(path,&st); }
/* fx-gta3 round 2 (F2, F3): a machine an earlier release seeded (the four dot files in the All Users
 * Start Menu, every migration done) goes through the production seeding, start_layout.h
 * sh_seed_start_menus, which customize_runtime.inc custom_seed calls:
 * - a Standard user's first session, no administrator logon yet (SETTINGS and the All Users folders
 *   read-only): no error, the user's own .fx-bc-disk-tools migrated, the machine dot files kept;
 * - the administrator's session: the four records made in SETTINGS, the dot files gone;
 * - neither re-seeds the menu nor re-runs any of the three layout migrations;
 * - a machine step left to do is no error for a Standard session and is done by the administrator's. */
static void seed_records(const char *seed)
{
    assert(geteuid()!=0);   /* read-only folders stand for the access policy only for an unprivileged user */
    char base[CFG_PATH_MAX],start[CFG_PATH_MAX],programs[CFG_PATH_MAX],quick[CFG_PATH_MAX],links[CFG_PATH_MAX];
    char machine[CFG_PATH_MAX],machine_dir[CFG_PATH_MAX],path[CFG_PATH_MAX],developer[CFG_PATH_MAX];
    assert(!sh_join(base,sizeof(base),seed,"updated") && !sh_join(start,sizeof(start),base,"Shared/Start Menu") &&
           !sh_join(programs,sizeof(programs),start,"Programs") && !sh_join(quick,sizeof(quick),base,"Shared/Quick Launch") &&
           !sh_join(links,sizeof(links),base,"Shared/Links") && !sh_join(machine_dir,sizeof(machine_dir),base,"System/Settings") &&
           !sh_join(machine,sizeof(machine),machine_dir,"desktop.cfg"));
    /* The image's programs and one that brought its own shortcut (fx-areafix2). */
    static struct desk_program list[DESK_MENU_MAX]; unsigned count=0;
    for (unsigned k=0;k<d.program_count && count+1<DESK_MENU_MAX;k++) if (strcmp(d.programs[k].name,"telegram")) list[count++]=d.programs[k];
    strcpy(list[count].name,"telegram"); strcpy(list[count].path,"/Programs/telegram"); count++;
    /* The earlier release's machine: seeded, every migration done, then the user's own changes. */
    assert(!sh_shortcut_add(programs,"/Programs/telegram","CiukiGram Messaging",NULL));
    assert(!sh_layout_seed(programs,list,count) && !sh_mkdirs(quick) && !sh_mkdirs(links) && !sh_mkdirs(machine_dir));
    static const char *const dots[]={".g20-seeded",".fx-iconaudit-layout",".fx-areafix1-names",".fx-areafix2-owned"};
    static const char *const records[]={"start-menu-g20.seed","start-menu-iconaudit-layout.seed",
                                        "start-menu-areafix1-names.seed","start-menu-areafix2-owned.seed"};
    for (unsigned k=0;k<4;k++) { assert(!sh_join(path,sizeof(path),start,dots[k]) && !sh_write_atomic(path,"1\n",2)); }
    assert(!sh_join(developer,sizeof(developer),programs,"Developer") && !sh_mkdirs(developer));
    /* What each migration would change, were it run again: a G20-named "netshare" shortcut to its
     * program (fx-areafix1), a Developer "telegram" beside the program's own (fx-areafix2), and a
     * deleted Phone Dialer (fx-iconaudit adds it) and a deleted seeded shortcut (the G20 seed). */
    assert(!sh_shortcut_add(developer,"/Programs/netshare","netshare",NULL));
    assert(!sh_shortcut_add(developer,"/Programs/telegram","telegram",NULL));
    char dialer[CFG_PATH_MAX]; int removed=0;
    for (unsigned k=0;k<desk_program_win32_count();k++) {
        const char *label,*group,*target=desk_program_win32(k,&label,&group);
        if (group && strcmp(target,"C:\\WINDOWS\\CDPLAYER.EXE") && !sh_layout_path(dialer,programs,group,label) && !unlink(dialer)) removed++;
    }
    assert(removed>0);
    char *before=tree_text(programs);
    /* The Standard user, whose profile an earlier release seeded too (.fx-bc-disk-tools). */
    char user[CFG_PATH_MAX],user_programs[CFG_PATH_MAX],user_settings[CFG_PATH_MAX],user_record[CFG_PATH_MAX];
    assert(!sh_join(user,sizeof(user),base,"Users/Standard") && !sh_join(user_programs,sizeof(user_programs),user,"Start Menu/Programs") &&
           !sh_join(user_settings,sizeof(user_settings),user,"Settings/desktop.cfg") && !sh_mkdirs(user_programs));
    assert(!sh_seed_record_at(user_record,sizeof(user_record),user_settings,"disk-tools"));
    assert(!sh_join(path,sizeof(path),user_programs,".fx-bc-disk-tools") && !sh_write_atomic(path,"1\n",2));
    struct sh_seed_places places={.start=start,.programs=programs,.quick=quick,.links=links,.machine_settings=machine,
                                  .user_programs=user_programs,.user_settings=user_settings,.disk_tools=1};
    char shared[CFG_PATH_MAX]; assert(!sh_join(shared,sizeof(shared),base,"Shared"));
    tree_mode(shared,0555); tree_mode(machine_dir,0555);
    for (unsigned pass=0;pass<2;pass++) {   /* the first session and the next one, still no administrator */
        assert(sh_seed_start_menus(&places,list,count)==0);
        assert(!exists(user_programs,".fx-bc-disk-tools") && !exists(user_programs,"Accessories"));
        struct stat st; assert(!stat(user_record,&st));
        for (unsigned k=0;k<4;k++) assert(exists(start,dots[k]) && !exists(machine_dir,records[k]));
        char *after=tree_text(programs); assert(!strcmp(before,after)); free(after);
    }
    puts("PASS fx-gta3 Standard session on an updated machine: no error, own .fx-bc-disk-tools migrated, machine markers kept until an administrator logs on");
    tree_mode(shared,0755); tree_mode(machine_dir,0755);
    /* The administrator's session (no profile of its own here: its disk-tool record is the machine's). */
    places.user_programs=""; places.user_settings="";
    places.disk_tools=0;
    for (unsigned pass=0;pass<2;pass++) {
        assert(sh_seed_start_menus(&places,list,count)==0);
        for (unsigned k=0;k<4;k++) assert(!exists(start,dots[k]) && exists(machine_dir,records[k]));
        char *after=tree_text(programs); assert(!strcmp(before,after)); free(after);
    }
    assert(exists(developer,"netshare.lnk") && exists(developer,"telegram.lnk"));
    puts("PASS fx-gta3 machine records: the four Start Menu dot files become SETTINGS records; nothing re-seeded, no migration re-run");
    /* A machine step still to do (the fx-areafix2 record and marker both absent): a Standard session
     * cannot do it and shows no error; the administrator's next session does it. */
    assert(!sh_join(path,sizeof(path),machine_dir,records[3]) && !unlink(path));
    tree_mode(shared,0555); tree_mode(machine_dir,0555);
    places.user_programs=user_programs; places.user_settings=user_settings; places.disk_tools=1;
    assert(sh_seed_start_menus(&places,list,count)==0);
    assert(exists(developer,"telegram.lnk") && !exists(machine_dir,records[3]));
    tree_mode(shared,0755); tree_mode(machine_dir,0755);
    places.user_programs=""; places.user_settings=""; places.disk_tools=0;
    assert(sh_seed_start_menus(&places,list,count)==0);
    assert(!exists(developer,"telegram.lnk") && exists(machine_dir,records[3]) && exists(developer,"netshare.lnk"));
    puts("PASS fx-gta3 a machine step left to do: no error for a Standard session, done at the administrator's session");
    free(before);
}

/* fx-startcollect: the seeded Collect logs for CiukiOS shortcut under PROGRAMS (Hardware Report's group):
 * 1 present, its target and argument those of the built-in System Tools row; 0 absent. */
static int collect_shortcut(const char *programs)
{
    char path[CFG_PATH_MAX]; struct stat st;
    const char *group=desk_program_start_group(SH_COLLECT_LOGS_PROGRAM);
    assert(group && !strcmp(group,"Accessories/System Tools")); /* l10n-ignore: folder path */
    assert(!sh_layout_path(path,programs,group,SH_COLLECT_LOGS_LABEL));
    if (stat(path,&st)) return 0;
    struct desk_launch_record *r=calloc(1,sizeof(*r)); assert(r);
    assert(!sh_shortcut_read(path,r));
    assert(!strcmp(r->target,"/Programs/hwreport") && !strcmp(r->arguments,"--collect") && !strcmp(r->label,"Collect logs for CiukiOS"));
    assert(!strcmp(du_icon_name(du_icon_collect_logs(r->target,r->arguments)),"document-save-as"));
    free(r); return 1;
}
static int record_exists(const char *machine,const char *what)
{ char record[CFG_PATH_MAX]; struct stat st; assert(!sh_seed_record_at(record,sizeof(record),machine,what)); return !stat(record,&st); }
/* fx-startcollect: Collect logs for CiukiOS is a seeded shortcut beside Hardware Report.
 * - The fresh seed (main's, through sh_seed_start_menus) writes it and marks testerlogs-collect done.
 * - Without Hardware Report there is none, and a fresh seed still marks the step done.
 * - A machine an earlier release seeded (the g20 record and the three migrations, no such shortcut) gets
 *   it once through the testerlogs-collect record: a Standard session leaves the step to the first
 *   administrator session; a shortcut the user deleted stays deleted; a machine without Hardware Report
 *   gets none and the step is done.
 * - The Start menu shows it in the session's language, as the other seeded shortcuts (seeded_label). */
static void collect_logs(const char *seed,const char *fresh_programs,const char *fresh_machine)
{
    assert(collect_shortcut(fresh_programs) && record_exists(fresh_machine,"testerlogs-collect"));
    puts("PASS fx-startcollect fresh seed: Collect logs for CiukiOS beside Hardware Report, /Programs/hwreport --collect, record made");
    static struct desk_program without[DESK_MENU_MAX]; unsigned count=0;
    for (unsigned k=0;k<d.program_count;k++) if (strcmp(d.programs[k].name,"hwreport")) without[count++]=d.programs[k];
    assert(count+1==d.program_count);
    char base[CFG_PATH_MAX],start[CFG_PATH_MAX],programs[CFG_PATH_MAX],quick[CFG_PATH_MAX],links[CFG_PATH_MAX];
    char machine_dir[CFG_PATH_MAX],machine[CFG_PATH_MAX],shared[CFG_PATH_MAX],path[CFG_PATH_MAX];
    struct sh_seed_places places={0};
    /* sets base..machine and places for one host machine under SEED/NAME */
#define COLLECT_MACHINE(name) do { \
        assert(!sh_join(base,sizeof(base),seed,name) && !sh_join(shared,sizeof(shared),base,"Shared") && \
               !sh_join(start,sizeof(start),shared,"Start Menu") && !sh_join(programs,sizeof(programs),start,"Programs") && \
               !sh_join(quick,sizeof(quick),shared,"Quick Launch") && !sh_join(links,sizeof(links),shared,"Links") && \
               !sh_join(machine_dir,sizeof(machine_dir),base,"System/Settings") && \
               !sh_join(machine,sizeof(machine),machine_dir,"desktop.cfg")); \
        places=(struct sh_seed_places){.start=start,.programs=programs,.quick=quick,.links=links,.machine_settings=machine, \
                                      .user_programs="",.user_settings="",.disk_tools=0}; \
    } while (0)
    /* A fresh seed without Hardware Report. */
    COLLECT_MACHINE("collect-fresh-nohw");
    assert(!sh_seed_start_menus(&places,without,count));
    assert(!collect_shortcut(programs) && record_exists(machine,"testerlogs-collect") && record_exists(machine,"g20"));
    puts("PASS fx-startcollect no Hardware Report: no Collect logs shortcut, the step marked done");
    /* An earlier release's machine: its seed (this one without the new shortcut) and its four records. */
    static const char *const earlier[]={"g20","iconaudit-layout","areafix1-names","areafix2-owned"};
    COLLECT_MACHINE("collect-earlier");
    assert(!sh_layout_seed(programs,d.programs,d.program_count) && !sh_mkdirs(quick) && !sh_mkdirs(links) && !sh_mkdirs(machine_dir));
    assert(!sh_layout_path(path,programs,desk_program_start_group("hwreport"),SH_COLLECT_LOGS_LABEL) && !unlink(path));
    assert(!collect_shortcut(programs));
    for (unsigned k=0;k<4;k++) { char record[CFG_PATH_MAX]; assert(!sh_seed_record_at(record,sizeof(record),machine,earlier[k]) && !sh_seed_record_mark(record)); }
    char *before=tree_text(programs);
    /* A Standard session first (SETTINGS and the All Users folders read-only): no error, nothing written. */
    tree_mode(shared,0555); tree_mode(machine_dir,0555);
    assert(sh_seed_start_menus(&places,d.programs,d.program_count)==0);
    assert(!collect_shortcut(programs) && !record_exists(machine,"testerlogs-collect"));
    { char *after=tree_text(programs); assert(!strcmp(before,after)); free(after); }
    tree_mode(shared,0755); tree_mode(machine_dir,0755);
    /* The first administrator session adds it, and only it. */
    assert(sh_seed_start_menus(&places,d.programs,d.program_count)==0);
    assert(collect_shortcut(programs) && record_exists(machine,"testerlogs-collect"));
    char *added=tree_text(programs);
    {
        char line[CFG_PATH_MAX+32]; struct stat st;
        assert(!sh_layout_path(path,programs,desk_program_start_group("hwreport"),SH_COLLECT_LOGS_LABEL) && !stat(path,&st));
        snprintf(line,sizeof(line),"%s %lld\n",path+strlen(programs),(long long)st.st_size);
        char *at=strstr(added,line); assert(at && strlen(added)==strlen(before)+strlen(line));
        assert(!strncmp(added,before,(size_t)(at-added)) && !strcmp(at+strlen(line),before+(at-added)));
    }
    assert(sh_seed_start_menus(&places,d.programs,d.program_count)==0);   /* once */
    { char *after=tree_text(programs); assert(!strcmp(added,after)); free(after); }
    /* The user deletes it: it stays deleted. */
    assert(!unlink(path));
    for (unsigned pass=0;pass<2;pass++) assert(sh_seed_start_menus(&places,d.programs,d.program_count)==0 && !collect_shortcut(programs));
    { char *after=tree_text(programs); assert(!strcmp(before,after)); free(after); }
    free(added); free(before);
    puts("PASS fx-startcollect earlier release's machine: added once by testerlogs-collect, left to the administrator, a deleted shortcut stays deleted");
    /* An earlier release's machine without Hardware Report. */
    COLLECT_MACHINE("collect-earlier-nohw");
    assert(!sh_layout_seed(programs,without,count) && !sh_mkdirs(machine_dir));
    for (unsigned k=0;k<4;k++) { char record[CFG_PATH_MAX]; assert(!sh_seed_record_at(record,sizeof(record),machine,earlier[k]) && !sh_seed_record_mark(record)); }
    assert(sh_seed_start_menus(&places,without,count)==0);
    assert(!collect_shortcut(programs) && record_exists(machine,"testerlogs-collect"));
    puts("PASS fx-startcollect earlier release's machine without Hardware Report: no shortcut, the step done");
#undef COLLECT_MACHINE
    /* Stored under the English name (one All Users tree for every user); the Start menu's System Tools
     * folder shows the session's language (production rows, shell.c desk_shell_areatest_menu). */
    const char *shown=!strcmp(language,"it") ? "Raccogli i registri per CiukiOS" : "Collect logs for CiukiOS";
    static const char tools_path[]="/Accessories/System Tools"; /* l10n-ignore: folder path */
    const struct sh_folder_snapshot *s=d.sh.custom; int tools=-1,stored=0;
    for (unsigned k=0;k<s->count;k++) {
        const struct sh_folder_item *e=&s->entries[k]; size_t n=strlen(e->path),t=sizeof(tools_path)-1;
        if (e->folder>=0 && n>=t && !strcmp(e->path+n-t,tools_path)) tools=e->folder;
        if (e->folder<0 && !strcmp(e->label,"Collect logs for CiukiOS")) { assert(!strcmp(e->icon,"tool:collect-logs")); stored++; }
    }
    assert(tools>=0 && stored==1);
    char row[DESK_AT_PAYLOAD_MAX+1]; int rows=desk_shell_areatest_menu(&d,SH_MENU_FOLDER_BASE+tools,0,row,sizeof(row)),listed=0;
    assert(rows>0);
    for (int i=0;i<rows;i++) {
        assert(desk_shell_areatest_menu(&d,SH_MENU_FOLDER_BASE+tools,(unsigned)i,row,sizeof(row))==rows);
        char *tab=strchr(row,'\t'); assert(tab); *tab=0;
        if (strcmp(row,shown)) { assert(strcmp(row,"Collect logs for CiukiOS")); continue; }   /* Italian never shows the English name */
        char *icon=tab+1,*end=strchr(icon,'\t'); assert(end); *end=0;
        assert(!strcmp(icon,"document-save-as")); listed++;
    }
    assert(listed==1);
    printf("PASS fx-startcollect shown name (%s): %s, icon document-save-as\n",language,shown);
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
    /* fx-gta3 round 2: through the production seeding (start_layout.h sh_seed_start_menus). */
    char settings[CFG_PATH_MAX],record[CFG_PATH_MAX],machine[CFG_PATH_MAX],quick[CFG_PATH_MAX],links[CFG_PATH_MAX];
    assert(!sh_join(settings,sizeof(settings),argv[3],"Settings/desktop.cfg"));
    assert(!sh_join(machine,sizeof(machine),argv[3],"System/Settings/desktop.cfg"));
    assert(!sh_join(quick,sizeof(quick),argv[3],"Quick Launch") && !sh_join(links,sizeof(links),argv[3],"Links"));
    struct sh_seed_places places={.start=start,.programs=programs,.quick=quick,.links=links,.machine_settings=machine,
                                  .user_programs="",.user_settings=settings,.disk_tools=1};
    assert(!sh_seed_start_menus(&places,d.programs,d.program_count));
    assert(!sh_seed_record_at(record,sizeof(record),settings,"disk-tools"));
    fresh_start_menu(start,record);
    assert(!sh_seed_record_at(record,sizeof(record),machine,"g20"));
    { struct stat st; assert(!stat(record,&st)); }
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
    census();
    migrate_names(argv[3]);
    deep_folders(argv[3]);
    owned_shortcuts(argv[3]);
    games_edition_labels();
    collect_logs(argv[3],programs,machine);   /* fx-startcollect: before seed_records, whose updated machine would add it */
    seed_records(argv[3]);
    free(d.sh.custom); d.sh.custom=NULL; free(d.pixels);
    puts("PASS fx-iconaudit menus");
    return 0;
}
