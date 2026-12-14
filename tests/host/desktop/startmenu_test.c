/* fx-startmenu: the trial's Start menu after an InstallShield setup (upd13s,
 * boot 156, Grand Theft Auto III). The host rebuilds the layout the owner
 * listed (All Users groups, the user's own Start Menu with a root shortcut
 * and the setups' nested groups, Favorites), writes each installer shortcut
 * in the bytes the Win32 IShellLink::Save writes (sdk/win32/shell/link.c,
 * CIUKLNK4 with a Windows target and the target's identity), scans it with
 * the production snapshot (customize_io.h) and lists every menu reachable
 * from Start through the production census (shell.c desk_shell_areatest_menu).
 * Phases: the layout before the setup, then the setup's folders created
 * "while the desktop runs" and scanned again (the worker's rescan after the
 * change notification), then capacity and deep nesting.
 * A failed check prints "CHECK-FAIL" and the process exits 1; built with
 * -DSTARTMENU_BASE the parts that need the fix's API are left out, so the
 * same layout can be run against the tree before the fix (reproduction).
 * argv: portrait.xrgb, work directory. SPDX-License-Identifier: MIT */
#include "fake.h"
#include "../../../apps/libdeskui/deskui.h"
#undef _SC_ARG_MAX   /* the host's unistd.h follows (customize_io.h), as iconaudit_menu_test.c */
#undef _SC_OPEN_MAX
#undef _SC_PAGESIZE
#undef _SC_THREAD_KEYS_MAX
#undef _SC_THREAD_STACK_MIN
#include "../../../apps/desktop/customize_io.h"
#include "../../../apps/desktop/disk_tools_io.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct desktop d;
static uint32_t portrait[256*256];
static unsigned failures;
static char work[CFG_PATH_MAX];

#define CHECK(cond,...) do { if (!(cond)) { failures++; printf("CHECK-FAIL %s:%d ",__FILE__,__LINE__); printf(__VA_ARGS__); putchar('\n'); } } while (0)

static const uint32_t *store_icon(const char *object, unsigned size) { return du_icon_argb(du_icon_name(object),size); }

static void path_of(char *out, const char *rel)
{
    int n=snprintf(out,CFG_PATH_MAX,"%s/%s",work,rel); assert(n>0 && n<CFG_PATH_MAX);
}
static void mkdir_rel(const char *rel) { char p[CFG_PATH_MAX]; path_of(p,rel); assert(!sh_mkdirs(p)); }
static void put32(uint8_t *p, uint32_t v) { p[0]=(uint8_t)v; p[1]=(uint8_t)(v>>8); p[2]=(uint8_t)(v>>16); p[3]=(uint8_t)(v>>24); }
/* An installer's shortcut as sdk/win32/shell/link.c save() writes it:
 * CIUKLNK4, show 1, icon index, the five counted fields, the target's
 * identity (file index, size, time, volume serial, type 1 = file). */
static void installer_link(const char *folder_rel, const char *name, const char *target, const char *args,
                           const char *cwd, const char *icon, unsigned index)
{
    char folder[CFG_PATH_MAX],path[CFG_PATH_MAX],file[80];
    path_of(folder,folder_rel); assert(!sh_mkdirs(folder));
    snprintf(file,sizeof(file),"%s.lnk",name); assert(!sh_join(path,sizeof(path),folder,file));
    uint8_t bytes[1024]={0}; const char *fields[]={name,target,args,cwd,icon};
    memcpy(bytes,"CIUKLNK4",8); put32(bytes+8,1); put32(bytes+12,index); put32(bytes+36,0);
    put32(bytes+40,0x1234); put32(bytes+48,2408448); put32(bytes+56,1004572800u); put32(bytes+64,0x5fb205d1u); put32(bytes+68,1);
    unsigned at=72;
    for (unsigned k=0;k<5;k++) { unsigned n=(unsigned)strlen(fields[k]); put32(bytes+16+k*4,n); memcpy(bytes+at,fields[k],n); at+=n; }
    FILE *f=fopen(path,"wb"); assert(f && fwrite(bytes,1,at,f)==at && !fclose(f));
    /* The candidate "parse failure": the scanner's reader takes these bytes. */
    struct desk_launch_record r; CHECK(!sh_shortcut_read(path,&r) && !strcmp(r.target,target) && !strcmp(r.arguments,args),
                                       "installer shortcut %s not decoded",path);
}
static void ciuki_link(const char *folder_rel, const char *program, const char *label)
{ char p[CFG_PATH_MAX]; path_of(p,folder_rel); assert(!sh_shortcut_add(p,program,label,NULL)); }
static void url_file(const char *folder_rel, const char *name, const char *url)
{
    char folder[CFG_PATH_MAX],path[CFG_PATH_MAX],file[80]; path_of(folder,folder_rel); assert(!sh_mkdirs(folder));
    snprintf(file,sizeof(file),"%s.url",name); assert(!sh_join(path,sizeof(path),folder,file));
    FILE *f=fopen(path,"w"); assert(f && fprintf(f,"[InternetShortcut]\r\nURL=%s\r\n",url)>0 && !fclose(f));
}

/* The machine (All Users) side the first logon seeds, plus the trial's own groups. */
static void layout_machine(void)
{
    mkdir_rel("All Users/Start Menu/Programs");
    ciuki_link("All Users/Start Menu/Programs/Accessories","/Programs/notepad","Notepad");
    ciuki_link("All Users/Start Menu/Programs/Accessories/Communications","/Programs/netshare","Network Neighborhood");
    ciuki_link("All Users/Start Menu/Programs/Accessories/Entertainment","/Programs/cdplayer","CD Player");
    /* Accessories\System Tools; fx-gta3: the seed record lives in a settings folder, outside the Start menu. */
    char tools[CFG_PATH_MAX],record[CFG_PATH_MAX]; path_of(tools,"All Users/Start Menu/Programs");
    mkdir_rel("Machine Settings"); path_of(record,"Machine Settings/disk-tools"); assert(!sh_disk_tools_seed(tools,record));
    ciuki_link("All Users/Start Menu/Programs/Developer","/Programs/ciukide","CiukIDE");
    ciuki_link("All Users/Start Menu/Programs/Games","/Programs/solitaire","Solitaire");
    ciuki_link("All Users/Start Menu/Programs/Games/Classic Games","/Programs/dosbox","Classic Game");
    mkdir_rel("All Users/Start Menu/Programs/StartUp");
    ciuki_link("All Users/Start Menu/Programs","/Programs/telegram","CiukiGram Messaging");
    ciuki_link("All Users/Start Menu/Programs","/Programs/dosbox","DOS Box");
    ciuki_link("All Users/Start Menu/Programs","/Programs/files","Files");
    ciuki_link("All Users/Start Menu/Programs","/Programs/mail","Mail and News");
    ciuki_link("All Users/Start Menu/Programs","/Programs/netsurf","NetSurf");
    ciuki_link("All Users/Start Menu/Programs","/Programs/terminal","Terminal");
    mkdir_rel("All Users/Desktop"); mkdir_rel("All Users/Quick Launch"); mkdir_rel("All Users/Favorites/Links");
    /* The user's Favorites as Windows 98 creates them. */
    url_file("CiukiUser/Favorites/Channels","CiukiOS Channel","http://example.invalid/channel");
    url_file("CiukiUser/Favorites/Links","Free Hotmail","http://example.invalid/mail");
    url_file("CiukiUser/Favorites/Media","Radio Station Guide","http://example.invalid/radio");
    url_file("CiukiUser/Favorites/Software Updates","Updates","http://example.invalid/update");
    url_file("CiukiUser/Favorites","CiukiOS Home","http://example.invalid/");
    /* The user's own Programs before the GTA III setup (earlier setups). */
    installer_link("CiukiUser/Start Menu/Programs/Mplayer.com","Mplayer","C:\\Mplayer\\mplayer.exe","","C:\\Mplayer","C:\\Mplayer\\mplayer.exe",0);
    installer_link("CiukiUser/Start Menu/Programs/Quake III Arena","Quake III Arena","C:\\Quake3\\quake3.exe","","C:\\Quake3","C:\\Quake3\\quake3.exe",0);
    installer_link("CiukiUser/Start Menu/Programs/Quake III Arena/Extras/Help","Readme","C:\\Quake3\\Help\\readme.htm","","C:\\Quake3\\Help","",0);
    installer_link("CiukiUser/Start Menu/Programs/Sierra/Half-Life","Half-Life","C:\\Sierra\\Half-Life\\hl.exe","-console","C:\\Sierra\\Half-Life","C:\\Sierra\\Half-Life\\hl.exe",0);
    installer_link("CiukiUser/Start Menu/Programs/Starcraft","Starcraft","C:\\Starcraft\\StarCraft.exe","","C:\\Starcraft","C:\\Starcraft\\StarCraft.exe",0);
    installer_link("CiukiUser/Start Menu/Programs/StartUp","Mplayer Tray","C:\\Mplayer\\mptray.exe","","C:\\Mplayer","",0);
    installer_link("CiukiUser/Start Menu/Programs/Team17/Worms Armageddon","Worms Armageddon","C:\\Team17\\WA\\WA.exe","","C:\\Team17\\WA","C:\\Team17\\WA\\WA.exe",0);
    installer_link("CiukiUser/Start Menu/Programs/WinRAR","WinRAR","C:\\Program Files\\WinRAR\\WinRAR.exe","","C:\\Program Files\\WinRAR","",0);
}
/* What the GTA III setup (pid 30, boot 156 lines 5300-5540) and the
 * Half-Life setup's "Utility Sierra" add while the desktop runs. */
static void layout_setup(void)
{
    const char *g="CiukiUser/Start Menu/Programs/Rockstar Games/GTAIII",*dir="C:\\Program Files\\Rockstar Games\\GTAIII";
    installer_link(g,"Play GTAIII","C:\\Program Files\\Rockstar Games\\GTAIII\\gta3.exe","",dir,"C:\\Program Files\\Rockstar Games\\GTAIII\\gta3.exe",0);
    installer_link(g,"Visit RockstarGames Website","C:\\Program Files\\Rockstar Games\\GTAIII\\rockstar.url","",dir,"",0);
    installer_link(g,"Read Me","C:\\Program Files\\Rockstar Games\\GTAIII\\ReadMe.txt","",dir,"",0);
    installer_link(g,"Uninstall GTAIII","C:\\WINDOWS\\IsUninst.exe","-f\"C:\\Program Files\\Rockstar Games\\GTAIII\\Uninst.isu\"",dir,"",0);
    installer_link("CiukiUser/Start Menu","Utility Sierra","C:\\Sierra\\Half-Life\\SierraUtil.exe","","C:\\Sierra\\Half-Life","",0);
}

/* The production scan of the worker (customize_runtime.inc): the roots, then every folder. */
static struct sh_folder_snapshot *scan(void)
{
    struct sh_folder_snapshot *s=calloc(1,sizeof(*s)); assert(s);
    static struct ciuki_settings cfg; cfg_defaults(&cfg);
    char user_programs[CFG_PATH_MAX]; path_of(user_programs,"CiukiUser/Start Menu/Programs");
    sh_snapshot_roots(s,&cfg,user_programs);
#ifndef STARTMENU_BASE
    char user_start[CFG_PATH_MAX]; path_of(user_start,"CiukiUser/Start Menu");
    CHECK(!strcmp(s->folders[SH_ROOT_USER_START],user_start),"user Start Menu root '%s'",s->folders[SH_ROOT_USER_START]);
#endif
    /* The machine roots of a native session (profile.h folder IDs 35, 36, 42, 34, 44). */
    path_of(s->folders[SH_ROOT_START],"All Users/Start Menu"); path_of(s->folders[SH_ROOT_PROGRAMS],"All Users/Start Menu/Programs");
    path_of(s->folders[SH_ROOT_QUICK],"All Users/Quick Launch"); path_of(s->folders[SH_ROOT_LINKS],"All Users/Favorites/Links");
    path_of(s->folders[SH_ROOT_DESKTOP],"All Users/Desktop"); path_of(s->folders[SH_ROOT_FAVORITES],"CiukiUser/Favorites");
    s->native_seeded=1;
    sh_snapshot_scan(s);
    return s;
}
static void adopt(struct sh_folder_snapshot *s) { free(d.sh.custom); d.sh.custom=s; }

/* A menu's rows through the production census: label, action, arg. */
struct row { char label[64]; int action, arg; };
static int rows(int kind, struct row *out, int cap)
{
    char text[DESK_AT_PAYLOAD_MAX+1];
    int count=desk_shell_areatest_menu(&d,kind,0,text,sizeof(text));
    if (count<0) return count;
    for (int i=0;i<count && i<cap;i++) {
        assert(desk_shell_areatest_menu(&d,kind,(unsigned)i,text,sizeof(text))==count);
        char *icon=strchr(text,'\t'); assert(icon); *icon=0;
        char *action=strchr(icon+1,'\t'); assert(action);
        char *end=NULL; out[i].action=(int)strtol(action+1,&end,10); assert(end && *end=='\t');
        out[i].arg=(int)strtol(end+1,NULL,10);
        snprintf(out[i].label,sizeof(out[i].label),"%s",text);
    }
    return count<cap ? count : cap;
}
static int find(const struct row *r, int n, const char *label)
{ for (int i=0;i<n;i++) if (!strcmp(r[i].label,label)) return i; return -1; }
/* The kind of the submenu row `label` of menu `kind`, or -1. */
static int sub(int kind, const char *label)
{
    struct row r[SH_ITEMS]; int n=rows(kind,r,SH_ITEMS);
    int i=find(r,n,label);
    return i>=0 && r[i].action==SH_ACT_SUBMENU ? r[i].arg : -1;
}
static void expect_menu(const char *name, int kind, const char *const *want, unsigned count)
{
    struct row r[SH_ITEMS]; int n=kind>=0 ? rows(kind,r,SH_ITEMS) : -1;
    int same=n==(int)count;
    for (unsigned k=0;same && k<count;k++) same=!strcmp(r[k].label,want[k]);
    if (!same) {
        printf("MENU %s kind %d:",name,kind); for (int k=0;k<n;k++) printf(" [%s]",r[k].label); putchar('\n');
    }
    CHECK(same,"menu %s differs from Windows 98's (%u rows wanted, %d shown)",name,count,n);
}
/* Every menu reachable from Start (the trial self-test's walk): no "More..." row. */
static unsigned walk_more_from(int start)
{
    static int kinds[256]; unsigned nk=1,more=0; kinds[0]=start;
    for (unsigned q=0;q<nk;q++) {
        struct row r[SH_ITEMS]; int n=rows(kinds[q],r,SH_ITEMS);
        for (int i=0;i<n;i++) {
            if (!strncmp(r[i].label,"More...",7)) { more++; printf("MORE kind %d row %d\n",kinds[q],i); }
            if (r[i].action!=SH_ACT_SUBMENU) continue;
            int known=0; for (unsigned k=0;k<nk;k++) known|=kinds[k]==r[i].arg;
            if (!known && nk<sizeof(kinds)/sizeof(*kinds)) kinds[nk++]=r[i].arg;
        }
    }
    printf("WALK menus=%u more=%u\n",nk,more);
    return more;
}
static unsigned walk_more(void) { return walk_more_from(SH_MENU_START); }

static const char *const programs_before[]={"Accessories","Developer","Games","Mplayer.com","Quake III Arena","Sierra","Starcraft","StartUp","Team17","WinRAR",
                                            "CiukiGram Messaging","DOS Box","Files","Mail and News","NetSurf","Terminal"};
static const char *const programs_after[]={"Accessories","Developer","Games","Mplayer.com","Quake III Arena","Rockstar Games","Sierra","Starcraft","StartUp","Team17","WinRAR",
                                           "CiukiGram Messaging","DOS Box","Files","Mail and News","NetSurf","Terminal"};
static const char *const gta[]={"Play GTAIII","Read Me","Uninstall GTAIII","Visit RockstarGames Website"};

static void check_groups(void)
{
    int programs=sub(SH_MENU_START,"Programs");
    CHECK(programs==SH_MENU_PROGRAMS,"Start has no Programs submenu");
    expect_menu("Sierra",sub(programs,"Sierra"),(const char *[]){"Half-Life"},1);
    expect_menu("Sierra\\Half-Life",sub(sub(programs,"Sierra"),"Half-Life"),(const char *[]){"Half-Life"},1);
    expect_menu("Team17",sub(programs,"Team17"),(const char *[]){"Worms Armageddon"},1);
    expect_menu("Team17\\Worms Armageddon",sub(sub(programs,"Team17"),"Worms Armageddon"),(const char *[]){"Worms Armageddon"},1);
    expect_menu("Quake III Arena",sub(programs,"Quake III Arena"),(const char *[]){"Extras","Quake III Arena"},2);
    expect_menu("Quake III Arena\\Extras\\Help",sub(sub(sub(programs,"Quake III Arena"),"Extras"),"Help"),(const char *[]){"Readme"},1);
    expect_menu("Games",sub(programs,"Games"),(const char *[]){"Classic Games","Solitaire"},2);
    /* StartUp: the All Users folder and the user's, one menu (fx-acc4 merge). */
    expect_menu("StartUp",sub(programs,"StartUp"),(const char *[]){"Mplayer Tray"},1);
    expect_menu("Favorites",sub(SH_MENU_START,"Favorites"),(const char *[]){"Channels","Links","Media","Software Updates","CiukiOS Home"},5);
    expect_menu("Favorites\\Links",sub(sub(SH_MENU_START,"Favorites"),"Links"),(const char *[]){"Free Hotmail"},1);
}

int main(int argc, char **argv)
{
    assert(argc==3);
    FILE *f=fopen(argv[1],"rb"); assert(f && fread(portrait,4,256*256,f)==256*256 && !fclose(f));
    snprintf(work,sizeof(work),"%s",argv[2]);
    fake_reset(); desk_init(&d,&fake_ops,1024,768);
    d.portrait=portrait; d.icon=store_icon; d.v3_cursor_hidden=1; desk_shell_enable(&d);
    strcpy(d.sh.cfg.theme,desk_theme_at(0)->name); desk_shell_apply(&d);

    /* 1. Before the setup. */
    layout_machine();
    adopt(scan());
    int programs=sub(SH_MENU_START,"Programs");
    expect_menu("Programs (before)",programs,programs_before,sizeof(programs_before)/sizeof(*programs_before));
    check_groups();
    CHECK(!walk_more(),"a menu offers More... before the setup");

    /* 2. The setup runs while the desktop is up; its folders change, the
     * watch signals and the worker scans again (the trial's start-scan
     * entries=110 -> 111 at line 5542). */
    layout_setup();
    adopt(scan());
    struct row r[SH_ITEMS]; int n=rows(SH_MENU_START,r,SH_ITEMS);
    CHECK(n>1 && !strcmp(r[0].label,"Utility Sierra") && r[0].action==SH_ACT_SHELL_ITEM && (r[1].action==SH_ACT_NONE || !r[1].label[0]),
          "Start's first row is '%s', not the root shortcut Utility Sierra",n>0 ? r[0].label : "");
    expect_menu("Programs (after)",sub(SH_MENU_START,"Programs"),programs_after,sizeof(programs_after)/sizeof(*programs_after));
    int rockstar=sub(SH_MENU_PROGRAMS,"Rockstar Games");
    expect_menu("Rockstar Games",rockstar,(const char *[]){"GTAIII"},1);
    expect_menu("Rockstar Games\\GTAIII",sub(rockstar,"GTAIII"),gta,4);
    check_groups();
    CHECK(!walk_more(),"a menu offers More... after the setup");
#ifndef STARTMENU_BASE
    CHECK(!d.sh.custom->truncated,"the trial layout does not fit the snapshot (folders %u, entries %u)",d.sh.custom->folders_count,d.sh.custom->count);
    printf("LAYOUT folders=%u entries=%u\n",d.sh.custom->folders_count,d.sh.custom->count);

    /* 3. A personal shortcut and an All Users one at the Start menu's top
     * merge by name, sorted (Windows 98 lists the Start Menu folder's own
     * shortcuts by name above Windows Update). */
    installer_link("All Users/Start Menu","Antivirus Scan","C:\\AV\\scan.exe","","C:\\AV","",0);
    adopt(scan()); n=rows(SH_MENU_START,r,SH_ITEMS);
    CHECK(n>2 && !strcmp(r[0].label,"Antivirus Scan") && !strcmp(r[1].label,"Utility Sierra"),"Start's top is not sorted: '%s' '%s'",r[0].label,r[1].label);

    /* 3b. Favorites rows hide .url as Windows 98 does (InternetShortcut has
     * NeverShowExt); Rename of such a row keeps the file's extension. */
    {
        struct sh_edit_request *e=calloc(1,sizeof(*e)); assert(e);
        e->operation=SH_EDIT_RENAME; path_of(e->path,"CiukiUser/Favorites/CiukiOS Home.url"); strcpy(e->name,"Home Page");
        CHECK(!sh_edit_apply(e),"rename of a Favorites row failed");
        char renamed[CFG_PATH_MAX]; struct stat st; path_of(renamed,"CiukiUser/Favorites/Home Page.url");
        CHECK(!stat(renamed,&st),"the renamed Internet shortcut lost its .url");
        free(e); adopt(scan());
        expect_menu("Favorites (renamed)",sub(SH_MENU_START,"Favorites"),(const char *[]){"Channels","Links","Media","Software Updates","Home Page"},5);
    }

    /* 3c. Round 2 (review M1): an imported bookmark collection (20 Favorites
     * folders x 25 Internet shortcuts) and a folder tree copied onto the
     * shared Desktop are read after the Start menu's own folders: the setup's
     * groups keep every row and no Programs menu offers Open Folder; only
     * folders past the snapshot's capacity (Favorites, Desktop) are cut. */
    for (unsigned g=0;g<20;g++) for (unsigned k=0;k<25;k++) {
        char folder[CFG_PATH_MAX],name[32]; snprintf(folder,sizeof(folder),"CiukiUser/Favorites/Imported %02u",g);
        snprintf(name,sizeof(name),"Site %02u",k); url_file(folder,name,"http://example.invalid/");
    }
    for (unsigned g=0;g<8;g++) { char folder[CFG_PATH_MAX]; snprintf(folder,sizeof(folder),"All Users/Desktop/Copied/Tree %u/Leaf",g); mkdir_rel(folder); }
    adopt(scan());
    printf("BOOKMARKS folders=%u entries=%u truncated=%d\n",d.sh.custom->folders_count,d.sh.custom->count,d.sh.custom->truncated);
    CHECK(d.sh.custom->truncated,"the bookmark collection fits the snapshot (entries %u)",d.sh.custom->count);
    rockstar=sub(SH_MENU_PROGRAMS,"Rockstar Games");
    expect_menu("Rockstar Games (bookmarks)",rockstar,(const char *[]){"GTAIII"},1);
    expect_menu("Rockstar Games\\GTAIII (bookmarks)",sub(rockstar,"GTAIII"),gta,4);
    expect_menu("Sierra\\Half-Life (bookmarks)",sub(sub(SH_MENU_PROGRAMS,"Sierra"),"Half-Life"),(const char *[]){"Half-Life"},1);
    expect_menu("Team17\\Worms Armageddon (bookmarks)",sub(sub(SH_MENU_PROGRAMS,"Team17"),"Worms Armageddon"),(const char *[]){"Worms Armageddon"},1);
    expect_menu("Programs (bookmarks)",SH_MENU_PROGRAMS,programs_after,sizeof(programs_after)/sizeof(*programs_after));
    CHECK(!walk_more_from(SH_MENU_PROGRAMS),"a Programs menu offers More... beside a bookmark collection");
    n=rows(SH_MENU_START,r,SH_ITEMS);
    for (int i=0;i<n;i++) CHECK(r[i].action!=SH_ACT_FOLDER_EXPLORE,"Start offers Open Folder beside a bookmark collection");
    for (unsigned g=0;g<20;g++) {
        char rel[CFG_PATH_MAX],path[CFG_PATH_MAX];
        for (unsigned k=0;k<25;k++) { snprintf(rel,sizeof(rel),"CiukiUser/Favorites/Imported %02u/Site %02u.url",g,k); path_of(path,rel); assert(!unlink(path)); }
        snprintf(rel,sizeof(rel),"CiukiUser/Favorites/Imported %02u",g); path_of(path,rel); assert(!rmdir(path));
    }
    for (unsigned g=0;g<8;g++) {
        char rel[CFG_PATH_MAX],path[CFG_PATH_MAX];
        snprintf(rel,sizeof(rel),"All Users/Desktop/Copied/Tree %u/Leaf",g); path_of(path,rel); assert(!rmdir(path));
        snprintf(rel,sizeof(rel),"All Users/Desktop/Copied/Tree %u",g); path_of(path,rel); assert(!rmdir(path));
    }
    { char path[CFG_PATH_MAX]; path_of(path,"All Users/Desktop/Copied"); assert(!rmdir(path)); }

    /* 4. Deep nesting: eight levels below a group, every level its own submenu. */
    char deep[CFG_PATH_MAX]="CiukiUser/Start Menu/Programs/Deep";
    for (unsigned k=1;k<=8;k++) { size_t l=strlen(deep); snprintf(deep+l,sizeof(deep)-l,"/Level %u",k); }
    installer_link(deep,"Bottom","C:\\Deep\\bottom.exe","","C:\\Deep","",0);
    adopt(scan());
    int kind=sub(SH_MENU_PROGRAMS,"Deep");
    for (unsigned k=1;k<=8 && kind>=0;k++) { char label[16]; snprintf(label,sizeof(label),"Level %u",k); kind=sub(kind,label); }
    expect_menu("Deep\\Level 1..8",kind,(const char *[]){"Bottom"},1);
    CHECK(!walk_more(),"a menu offers More... with deep nesting");

    /* 5. Capacity: a folder past SH_MENU_FOLDER_ITEMS offers Open Folder in
     * its own menu only; every other menu stays as Windows 98 shows it. */
    for (unsigned k=0;k<=SH_MENU_FOLDER_ITEMS;k++) {
        char name[32]; snprintf(name,sizeof(name),"Tool %03u",k);
        installer_link("CiukiUser/Start Menu/Programs/Huge",name,"C:\\Huge\\tool.exe","","C:\\Huge","",0);
    }
    adopt(scan());
    int huge=sub(SH_MENU_PROGRAMS,"Huge"); n=huge>=0 ? rows(huge,r,SH_ITEMS) : 0;
    CHECK(n==SH_MENU_FOLDER_ITEMS+1 && r[n-1].action==SH_ACT_FOLDER_EXPLORE,"Huge: %d rows, last '%s'",n,n ? r[n-1].label : "");
    CHECK(walk_more()==1,"Open Folder appears outside the folder that is cut");
    /* Folders past the snapshot's capacity (two sets of 60 groups, the
     * second scanned last): only the parent whose sub-folders are missing
     * offers Open Folder; its parent, Programs and Start do not. */
    for (unsigned k=0;k<60;k++) {
        char group[CFG_PATH_MAX]; snprintf(group,sizeof(group),"CiukiUser/Start Menu/Programs/Many/Set A/Group %03u",k); mkdir_rel(group);
        snprintf(group,sizeof(group),"CiukiUser/Start Menu/Programs/Many/Set B/Group %03u",k); mkdir_rel(group);
    }
    adopt(scan());
    CHECK(d.sh.custom->folders_count==SH_FOLDERS && d.sh.custom->truncated,"the folder capacity was not reached (%u)",d.sh.custom->folders_count);
    int many=sub(SH_MENU_PROGRAMS,"Many"),set_b=sub(many,"Set B"); n=set_b>=0 ? rows(set_b,r,SH_ITEMS) : 0;
    CHECK(n>0 && r[n-1].action==SH_ACT_FOLDER_EXPLORE,"Set B: no Open Folder for the folders past capacity");
    n=many>=0 ? rows(many,r,SH_ITEMS) : 0;
    CHECK(n==2,"Many lists %d rows",n);
    for (int i=0;i<n;i++) CHECK(r[i].action!=SH_ACT_FOLDER_EXPLORE,"Many offers Open Folder for a sub-folder's cut");
    n=rows(SH_MENU_PROGRAMS,r,SH_ITEMS);
    for (int i=0;i<n;i++) CHECK(r[i].action!=SH_ACT_FOLDER_EXPLORE,"Programs offers Open Folder for a sub-folder's cut");
    n=rows(SH_MENU_START,r,SH_ITEMS);
    for (int i=0;i<n;i++) CHECK(r[i].action!=SH_ACT_FOLDER_EXPLORE,"Start offers Open Folder for a sub-folder's cut");
#endif
    free(d.sh.custom); d.sh.custom=NULL;
    if (failures) { printf("FAIL fx-startmenu %u checks\n",failures); return 1; }
    puts("PASS fx-startmenu trial Start menu");
    return 0;
}
