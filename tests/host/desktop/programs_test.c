/* Production inventory/removal against a fixture registry, manifest and tree. */
#include "../../../apps/control/programs.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
static struct cp_program_store store;
static struct desk_uninstall_entry entries[96];
static unsigned games=31,registered=1,keep_key,runs,logs,icons,save_failure,saves,key_checks,display_icon;
/* fx-acc12: the next check_fail checks answer check_error (a registry
 * service that did not answer in time, or a lasting refusal). */
static unsigned check_fail;static int check_error=-EPIPE;
static int check_key(void *ctx,const char *key){(void)ctx;assert(!strcmp(key,"HKCU/fixture"));key_checks++;if(check_fail){check_fail--;return check_error;}return registered;}
static int persist(void *ctx){(void)ctx;saves++;return save_failure ? -EIO : 0;}
static char logged[256];
static int registry(void *ctx,struct desk_uninstall_entry *out,unsigned cap)
{
    (void)ctx;assert(cap>=2);
    if(!registered)return 0;
    out[0]=(struct desk_uninstall_entry){.name="Zulu Win32",.key="HKCU/fixture",.command="C:\\Programs\\Win\\remove.exe",.version="2.4",.publisher="Fixture",.estimated_kb=5};
    if(display_icon)strcpy(out[0].icon,"\"C:\\Programs\\Win\\APP.EXE\",2");
    return 1;
}
static int run(void *ctx,const char *key)
{(void)ctx;assert(!strcmp(key,"HKCU/fixture"));runs++;if(!keep_key)registered=0;return 0;}
static void file(const char *,const void *,size_t);
static int exists(const char *);
static int game(void *ctx,unsigned id,int remove,uint32_t *bytes)
{
    (void)ctx;assert(id && id<=5);*bytes=8192;
    char pending[64];snprintf(pending,sizeof(pending),"/System/REMOVE%u.PND",id);
    if(remove){games&=~(1u<<(id-1));file(pending,"",0);return 1;}
    return exists(pending) ? 2 : !!(games&(1u<<(id-1)));
}
static unsigned traces;static void trace_line(void *ctx,const char *text){(void)ctx;assert(strstr(text,"[control] remove settle name=Zulu Win32 check="));traces++;}
static void log_line(void *ctx,const char *text)
{(void)ctx;logs++;snprintf(logged,sizeof(logged),"%s",text);}
/* fx-accuninst fixtures: the bundled title's registration, the delegated
 * uninstaller's temporary copy and the serial inventory records. */
static unsigned unregistered,unregister_fail,delegate,pauses,epochs,newer_calls;
static int unregister(void *ctx,unsigned id)
{(void)ctx;assert(id && id<=5);if(unregister_fail)return -EIO;unregistered|=1u<<(id-1);return id==1 ? -ENOENT : 0;}
static uint64_t epoch(void *ctx){(void)ctx;epochs++;return 77;}
static int newer(void *ctx,uint64_t since){(void)ctx;assert(since==77);newer_calls++;return delegate ? 1 : 0;}
static void pause_once(void *ctx){(void)ctx;pauses++;if(delegate && !--delegate)registered=0;}
static char captured[16384];static unsigned captured_lines;
/* fx-accuninst G1: the DOS Box programs (kernel TITLE_LIST/REMOVE). */
static int dos_state=2,dos_removes;static char dos_removed[16];
static int dos_titles(void *ctx,char *text,unsigned cap)
{(void)ctx;assert(cap>=64);if(dos_state<0)return dos_state;snprintf(text,cap,dos_state==2 ? "CIUKTEST\t96\nSECOND\t8\n" : "SECOND\t8\n");return dos_state;}
static int dos_remove(void *ctx,const char *name,uint32_t *kib)
{(void)ctx;dos_removes++;snprintf(dos_removed,sizeof(dos_removed),"%s",name);*kib=96;if(!strcmp(name,"CIUKTEST"))dos_state=1;return 0;}
static void capture(void *ctx,const char *text)
{(void)ctx;captured_lines++;size_t n=strlen(captured);snprintf(captured+n,sizeof(captured)-n,"%s",text);}
static void forget(void *ctx,const char *name)
{(void)ctx;assert(*name);icons++;}
static void file(const char *rel,const void *bytes,size_t count)
{char path[1024];snprintf(path,sizeof(path),"%s%s",store.root,rel);FILE *f=fopen(path,"wb");assert(f);assert(fwrite(bytes,1,count,f)==count);assert(!fclose(f));}
static void link_file(const char *rel,const char *name,const char *target,const char *args)
{
    struct desk_launch_record r={.show=1};strcpy(r.label,name);strcpy(r.target,target);strcpy(r.arguments,args);
    uint8_t b[4096];unsigned n=desk_link_encode(&r,b,sizeof(b));assert(n);file(rel,b,n);
}
static unsigned find(const char *name)
{int n=cp_program_list(&store,entries,96);assert(n>0);for(int i=0;i<n;i++)if(!strcmp(entries[i].name,name))return (unsigned)i;fprintf(stderr,"missing fixture entry: %s\n",name);assert(0);return 0;}
static int exists(const char *rel)
{char p[1024];snprintf(p,sizeof(p),"%s%s",store.root,rel);return !access(p,F_OK);}
int main(int argc,char **argv)
{
    assert(argc==2);store=(struct cp_program_store){.root=argv[1],.registry_list=registry,.registry_run=run,.registry_check=check_key,.game=game,.log=log_line,.forget_icon=forget,.persist=persist,
        .profile="/Windows/Profiles/u000003e8", /* sec-user-04 */
        .unregister_game=unregister,.epoch=epoch,.newer=newer,.pause=pause_once, /* fx-accuninst */
        .trace=trace_line, /* fx-acc12 */
        .dos_titles=dos_titles,.dos_remove=dos_remove};
    /* External-only launch record: no internal record may mask discovery. */
    link_file("/Games/External.ciuki","External DOS launch","C:\\Games\\Test\\GAME.EXE","");
    link_file("/Windows/Start Menu/Programs/DosUser.lnk","User DOS","C:\\Programs\\DosUser\\RUN.BAT","");
    link_file("/Windows/Desktop/DOS.lnk","DOS shortcut","/Games/Test/GAME.EXE","");
    link_file("/Windows/Desktop/Other.lnk","Other","/Games/Tester/GAME.EXE","");
    link_file("/Windows/Start Menu/Programs/Win.lnk","Win","C:\\Programs\\Win\\APP.EXE","");
    link_file("/Windows/Desktop/Quake.lnk","Quake shortcut","/Programs/dosbox","--name=Quake \\QUAKE\\QUAKE.EXE");
    link_file("/Windows/Desktop/Native.lnk","Native shortcut","/Programs/UserNative","");
    link_file("/Documents/Desktop/Native.lnk","Native shortcut","/Programs/UserNative","");
    file("/Programs/UserNative","\177ELF",4);file("/Programs/control","\177ELF",4);file("/Programs/hwreport","\177ELF",4);
    file("/System/tests/sectest","\177ELF",4);
    file("/System/tests/demo","\177ELF",4);
    file("/System/tests/gfxdemo","\177ELF",4);
    file("/System/tests/libc_smoke","\177ELF",4);
    struct desk_uninstall_entry limited[4];
    assert(cp_program_list(&store,limited,4)==4 && limited[0].inventory_more);
    /* fx-sshchk decision 1: no CiukiOS system part is a row (they are CiukiOS
     * Setup components); in-box /Programs entries are not rows at all. */
    unsigned protected_rows=0;for(unsigned j=0;j<4;j++)protected_rows+=limited[j].system_component;assert(protected_rows==0);
    unsigned i=find("External DOS launch");assert(entries[i].kind==DESK_PROGRAM_DOS && entries[i].disk_bytes);
    int n=cp_program_list(&store,entries,96);assert(n>=10);
    for(int j=0;j<n;j++) {
        assert(strcasecmp(entries[j].name,"sectest"));
        assert(strcasecmp(entries[j].name,"demo"));
        assert(strcasecmp(entries[j].name,"gfxdemo"));
        assert(strcasecmp(entries[j].name,"libc_smoke"));
    }
    assert(exists("/System/tests/sectest"));
    for(int j=1;j<n;j++)assert(strcasecmp(entries[j-1].name,entries[j].name)<=0);
    /* fx-sshchk: in-box programs are Windows Setup components, never rows;
     * a forged row for one is still refused. */
    for(int j=0;j<n;j++)assert(strcmp(entries[j].name,"hwreport") && strcmp(entries[j].name,"control"));
    {struct desk_uninstall_entry forged={.name="hwreport",.kind=DESK_PROGRAM_NATIVE,.location="/Programs/hwreport"};
     assert(cp_program_remove(&store,&forged)==-EPERM && exists("/Programs/hwreport"));
     strcpy(forged.location,"/Programs/control");assert(cp_program_remove(&store,&forged)==-EPERM && exists("/Programs/control"));}
    i=find("DOOM (shareware)");assert(!strcmp(entries[i].version,"1.9") && !strcmp(entries[i].publisher,"id Software") && strstr(entries[i].licence,"/system/licenses/"));
    /* fx-exeicons: DisplayIcon names the icon; without it, the Start menu
     * shortcut whose target lies in the program's folder (Win.lnk), never
     * the one that runs its uninstaller, and not a mere name match. */
    link_file("/Windows/Start Menu/Programs/Remove Zulu Win32.lnk","Remove Zulu Win32","C:\\Programs\\Win\\remove.exe","");
    link_file("/Windows/Start Menu/Programs/Zulu Win32 Readme.lnk","Zulu Win32 Readme","C:\\Docs\\zulu.txt","");
    i=find("Zulu Win32");assert(!strcmp(entries[i].icon,"/Windows/Start Menu/Programs/Win.lnk"));
    display_icon=1;i=find("Zulu Win32");assert(!strcmp(entries[i].icon,"/Programs/Win/APP.EXE|2"));display_icon=0;
    char removal[1024];snprintf(removal,sizeof(removal),"%s/Windows/Start Menu/Programs/Remove Zulu Win32.lnk",store.root);assert(!unlink(removal));
    snprintf(removal,sizeof(removal),"%s/Windows/Start Menu/Programs/Zulu Win32 Readme.lnk",store.root);assert(!unlink(removal));
    i=find("Zulu Win32");assert(!strcmp(entries[i].location,"/Programs/Win"));keep_key=1;assert(cp_program_remove(&store,&entries[i])==-EAGAIN && exists("/Windows/Start Menu/Programs/Win.lnk"));
    /* sec-user-04: the session's own Start Menu and Desktop shortcuts
     * (Windows XP per-user scope) are cleaned with the machine ones. */
    link_file("/Windows/Profiles/u000003e8/Start Menu/Programs/Win personal.lnk","Win personal","C:\\Programs\\Win\\APP.EXE","");
    link_file("/Windows/Profiles/u000003e8/Documents/Desktop/Win.lnk","Win","C:\\Programs\\Win\\APP.EXE","");
    link_file("/Windows/Profiles/u000003e8/Documents/Desktop/Keep.lnk","Keep","C:\\Programs\\Other\\APP.EXE","");
    keep_key=0;assert(!cp_program_remove(&store,&entries[i]) && runs==2 && key_checks==2 && !exists("/Windows/Start Menu/Programs/Win.lnk"));
    assert(!exists("/Windows/Profiles/u000003e8/Start Menu/Programs/Win personal.lnk") && !exists("/Windows/Profiles/u000003e8/Documents/Desktop/Win.lnk"));
    assert(exists("/Windows/Profiles/u000003e8/Documents/Desktop/Keep.lnk"));
    puts("PASS sec-user-04 Add/Remove: per-user Start Menu and Desktop shortcuts removed with the machine ones");
    i=find("External DOS launch");assert(!cp_program_remove(&store,&entries[i]));
    assert(!exists("/Games/Test") && !exists("/Windows/Desktop/DOS.lnk") && exists("/Windows/Desktop/Other.lnk"));
    assert(!exists("/Games/External.ciuki"));
    i=find("User DOS");assert(entries[i].kind==DESK_PROGRAM_DOS && !cp_program_remove(&store,&entries[i]) && !exists("/Programs/DosUser"));
    i=find("Native shortcut");assert(!cp_program_remove(&store,&entries[i]) && !exists("/Programs/UserNative") && !exists("/Documents/Desktop/Native.lnk"));
    i=find("UserDirectory");assert(!cp_program_remove(&store,&entries[i]) && !exists("/Programs/UserDirectory"));
    link_file("/Windows/Desktop/Doom.lnk","Doom shortcut","C:\\Programs\\dosbox","--name=Doom \\doom\\doom.exe");
    link_file("/Windows/Desktop/Quake2.lnk","Quake alternate","c:\\programs\\dosbox","\\quake\\quake.exe -optional");
    i=find("DOOM (shareware)");assert(!cp_program_remove(&store,&entries[i]) && !exists("/Windows/Desktop/Doom.lnk"));
    char blocked[1024];snprintf(blocked,sizeof(blocked),"%s/system/settings/dos-game-3.cfg",store.root);
    assert(!unlink(blocked) && !mkdir(blocked,0700));
    i=find("Quake (shareware)");assert(cp_program_remove(&store,&entries[i])==-EISDIR);
    assert(exists("/System/REMOVE3.PND") && !(games&4));
    assert(!rmdir(blocked));i=find("Quake (shareware)");
    save_failure=1;assert(cp_program_remove(&store,&entries[i])==-EIO);
    assert(exists("/System/REMOVE3.PND") && exists("/Windows/Desktop/Quake.lnk") && saves);
    save_failure=0;i=find("Quake (shareware)");
    assert(!cp_program_remove(&store,&entries[i]) && !(games&4));
    assert(!exists("/System/REMOVE3.PND") && !exists("/system/settings/dos-game-3.cfg") && !exists("/Windows/Desktop/Quake.lnk") && icons>=7);
    assert(strstr(logged,"[control] remove name=Quake (shareware) kind=bundled-dos result=0") && logs==12);
    assert(exists("/system/licenses/quake-shareware-UPSTREAM.json"));
    link_file("/Windows/Desktop/Duke.lnk","Duke shortcut","/Programs/dosbox","--name=Duke Nukem 3D \\DUKE3D\\DUKE3D.BAT");
    i=find("Duke Nukem 3D (shareware)");assert(entries[i].kind==DESK_PROGRAM_GAME && entries[i].game==5 && !strcmp(entries[i].location,"/DUKE3D") &&
        !strcmp(entries[i].version,"1.3d") && strstr(entries[i].publisher,"3D Realms") &&
        !strcmp(entries[i].licence,"/system/licenses/duke3d-shareware-LICENSE.TXT"));
    assert(!cp_program_remove(&store,&entries[i]) && !(games&16) && !exists("/System/REMOVE5.PND") && !exists("/Windows/Desktop/Duke.lnk"));
    assert(exists("/system/licenses/duke3d-shareware-UPSTREAM.json") && (games&1));
    /* Owner 2026-10-25: the Warcraft II demo is the fourth bundled DOS game (/WAR2, package war2-demo). */
    link_file("/Windows/Desktop/Warcraft.lnk","Warcraft shortcut","/Programs/dosbox","--name=Warcraft II \\WAR2\\WAR2.BAT");
    i=find("Warcraft II (demo)");assert(entries[i].kind==DESK_PROGRAM_GAME && entries[i].game==4 && !strcmp(entries[i].location,"/WAR2") &&
        !strcmp(entries[i].publisher,"Blizzard Entertainment") && !strcmp(entries[i].version,"1.20elc") &&
        !strcmp(entries[i].licence,"/system/licenses/war2-demo-VENDOR.TXT"));
    assert(!cp_program_remove(&store,&entries[i]) && !(games&8) && !exists("/System/REMOVE4.PND") && !exists("/Windows/Desktop/Warcraft.lnk"));
    assert(exists("/system/licenses/war2-demo-UPSTREAM.json") && (games&1));
    struct desk_uninstall_entry bad={.name="bad",.kind=DESK_PROGRAM_NATIVE,.location="/Programs/../System"};
    assert(cp_program_remove(&store,&bad)==-EPERM);
    strcpy(bad.location,"/Programs");assert(cp_program_remove(&store,&bad)==-EPERM);
    char dangerous[1024],outside[1024];
    snprintf(dangerous,sizeof(dangerous),"%s/Programs/SymlinkTest",store.root);assert(!mkdir(dangerous,0700));
    snprintf(dangerous,sizeof(dangerous),"%s/Programs/SymlinkTest/link",store.root);
    snprintf(outside,sizeof(outside),"%s/Programs/control",store.root);assert(!symlink(outside,dangerous));
    strcpy(bad.location,"/Programs/SymlinkTest");assert(cp_program_remove(&store,&bad)==-EINVAL && exists("/Programs/control"));assert(!unlink(dangerous));
    assert(cp_program_contains("/Games/Test","C:\\Games\\Test\\A.EXE"));
    assert(!cp_program_contains("/Games/Test","/Games/Tester/A.EXE") && !cp_program_contains("/Games/Test","/Games/Test/../Other"));
    assert(cp_program_installer("/mnt/d/SETUP.EXE") && cp_program_installer("/mnt/e/install.exe") && cp_program_installer("/mnt/d/RUN.BAT") && !cp_program_installer("/mnt/d/game.exe"));
    puts("PASS Add/Remove Programs: sorted unified inventory, provenance, protected components, all removal kinds, stale registry key, shortcut boundaries, settings, licences, log");
    /* fx-accuninst 1: the removed bundled titles' registrations are gone
     * (DOOM, Quake, Duke, Warcraft above); an absent one (Wolfenstein) is
     * not an error; a refused registry write keeps the pending marker, the
     * settings and the shortcuts for a complete retry. */
    assert(unregistered==(2u|4u|8u|16u));
    link_file("/Windows/Desktop/Wolf.lnk","Wolf shortcut","/Programs/dosbox","\"--name=Wolfenstein 3D\" \"\\WOLF3D\\WOLF3D.EXE\"");
    file("/system/settings/dos-game-1.cfg","kernel=0\n",9);
    unregister_fail=1;i=find("Wolfenstein 3D (shareware)");assert(cp_program_remove(&store,&entries[i])==-EIO);
    assert(exists("/System/REMOVE1.PND") && exists("/Windows/Desktop/Wolf.lnk") && !(games&1) && !(unregistered&1));
    unregister_fail=0;i=find("Wolfenstein 3D (shareware)");
    assert(!cp_program_remove(&store,&entries[i]) && (unregistered&1) && !exists("/System/REMOVE1.PND") && !exists("/Windows/Desktop/Wolf.lnk"));
    assert(!exists("/system/settings/dos-game-1.cfg"));
    puts("PASS fx-accuninst bundled title: registration removed with the title, a failed registry write retried in full");
    /* fx-accuninst 2: in-box programs are the system's, whatever their
     * catalogue (ScanDisk, Printers, the card games, NetSurf, tcc, the
     * installer store); a user's own program beside them stays removable. */
    char dir[1024];
    file("/Programs/scandisk","\177ELF",4);file("/Programs/printers","\177ELF",4);file("/Programs/mines","\177ELF",4);
    file("/Programs/netsurf","\177ELF",4);file("/Programs/tcc","\177ELF",4);
    snprintf(dir,sizeof(dir),"%s/Programs/Installers",store.root);assert(!mkdir(dir,0700));
    file("/Programs/Installers/Q3ADemo.exe","MZ",2);
    static const char *const inbox[]={"scandisk","printers","mines","netsurf","tcc","Installers"};
    n=cp_program_list(&store,entries,96);assert(n>0);
    for(unsigned k=0;k<sizeof(inbox)/sizeof(*inbox);k++){
        char where[64];snprintf(where,sizeof(where),"/Programs/%s",inbox[k]);
        for(int j=0;j<n;j++)assert(strcasecmp(entries[j].name,inbox[k]) && strcasecmp(entries[j].location,where));
        struct desk_uninstall_entry forged={.kind=DESK_PROGRAM_NATIVE};
        snprintf(forged.name,sizeof(forged.name),"%s",inbox[k]);snprintf(forged.location,sizeof(forged.location),"%s",where);
        assert(cp_program_remove(&store,&forged)==-EPERM && exists(where));
    }
    puts("PASS fx-accuninst/fx-sshchk in-box programs are Windows Setup components: not listed, never deleted by Remove");
    /* fx-accuninst 3: a DOS/native removal whose files cannot all be opened
     * for writing (in use, read-only, refused) deletes nothing. */
    snprintf(dir,sizeof(dir),"%s/Games/Locked",store.root);assert(!mkdir(dir,0700));
    file("/Games/Locked/A.EXE","MZ",2);file("/Games/Locked/B.DAT","data",4);file("/Games/Locked/Z.CFG","cfg",3);
    link_file("/Windows/Desktop/Locked.lnk","Locked game","C:\\Games\\Locked\\A.EXE","");
    char held[1024];snprintf(held,sizeof(held),"%s/Games/Locked/B.DAT",store.root);
    if(geteuid()){
        assert(!chmod(held,0444));
        i=find("Locked game");assert(entries[i].kind==DESK_PROGRAM_DOS && cp_program_remove(&store,&entries[i])==-EACCES);
        assert(exists("/Games/Locked/A.EXE") && exists("/Games/Locked/B.DAT") && exists("/Games/Locked/Z.CFG") && exists("/Windows/Desktop/Locked.lnk"));
        assert(strstr(logged,"[control] remove name=Locked game kind=dos result=-13"));
        assert(!chmod(held,0644));
    }
    i=find("Locked game");assert(!cp_program_remove(&store,&entries[i]) && !exists("/Games/Locked") && !exists("/Windows/Desktop/Locked.lnk"));
    puts("PASS fx-accuninst a refused file leaves the whole DOS program and its shortcuts in place");
    /* fx-accuninst 4: shortcuts removed by Add/Remove take their emptied
     * Start menu group (machine and personal) with them; a group holding
     * another program's shortcut and StartUp stay. */
    snprintf(dir,sizeof(dir),"%s/Games/Grouped",store.root);assert(!mkdir(dir,0700));
    file("/Games/Grouped/RUN.BAT","@echo off\r\n",11);
    static const char *const groups[]={"/Windows/Start Menu/Programs/Grouped Game","/Windows/Start Menu/Programs/Shared Group",
        "/Windows/Start Menu/Programs/StartUp","/Windows/Profiles/u000003e8/Start Menu/Programs/Grouped Personal"};
    for(unsigned k=0;k<4;k++){snprintf(dir,sizeof(dir),"%s%s",store.root,groups[k]);assert(!mkdir(dir,0700) || errno==EEXIST);}
    link_file("/Windows/Start Menu/Programs/Grouped Game/Play.lnk","Grouped game","C:\\Games\\Grouped\\RUN.BAT","");
    link_file("/Windows/Start Menu/Programs/Grouped Game/Readme.lnk","Grouped game","C:\\Games\\Grouped\\README.TXT","");
    link_file("/Windows/Start Menu/Programs/Shared Group/Play.lnk","Grouped game","C:\\Games\\Grouped\\RUN.BAT","");
    link_file("/Windows/Start Menu/Programs/Shared Group/Other.lnk","Other","C:\\Games\\Elsewhere\\RUN.BAT","");
    link_file("/Windows/Start Menu/Programs/StartUp/Grouped.lnk","Grouped game","C:\\Games\\Grouped\\RUN.BAT","");
    link_file("/Windows/Profiles/u000003e8/Start Menu/Programs/Grouped Personal/Play.lnk","Grouped game","C:\\Games\\Grouped\\RUN.BAT","");
    i=find("Grouped game");assert(!cp_program_remove(&store,&entries[i]) && !exists("/Games/Grouped"));
    assert(!exists("/Windows/Start Menu/Programs/Grouped Game") && !exists("/Windows/Profiles/u000003e8/Start Menu/Programs/Grouped Personal"));
    assert(exists("/Windows/Start Menu/Programs/Shared Group/Other.lnk") && !exists("/Windows/Start Menu/Programs/Shared Group/Play.lnk"));
    assert(exists("/Windows/Start Menu/Programs/StartUp") && !exists("/Windows/Start Menu/Programs/StartUp/Grouped.lnk"));
    assert(exists("/Windows/Start Menu/Programs") && exists("/Windows/Profiles/u000003e8/Start Menu/Programs"));
    puts("PASS fx-accuninst emptied Start menu groups removed with their shortcuts; shared groups and StartUp kept");
    /* fx-accuninst 5: an uninstaller that hands over to a temporary copy
     * (NSIS Au_.exe) exits with the key still present; removal waits while a
     * process started after the UninstallString lives, then succeeds. A
     * cancelled one (key kept, no such process) fails at once. */
    registered=1;keep_key=1;delegate=3;pauses=newer_calls=0;unsigned before=epochs;
    link_file("/Windows/Desktop/Zulu.lnk","Zulu","C:\\Programs\\Win\\APP.EXE","");
    i=find("Zulu Win32");assert(!cp_program_remove(&store,&entries[i]));
    assert(epochs==before+1 && pauses==3 && newer_calls==3 && !registered && !exists("/Windows/Desktop/Zulu.lnk"));
    registered=1;keep_key=1;delegate=0;pauses=newer_calls=0;
    link_file("/Windows/Desktop/Zulu.lnk","Zulu","C:\\Programs\\Win\\APP.EXE","");
    i=find("Zulu Win32");assert(cp_program_remove(&store,&entries[i])==-EAGAIN);
    assert(!pauses && newer_calls==1 && registered && exists("/Windows/Desktop/Zulu.lnk"));
    keep_key=0;
    puts("PASS fx-accuninst delegated uninstaller awaited until its key goes; a cancelled one reports at once and keeps its shortcuts");
    /* fx-acc12: the registry service misses its deadline (1062, -EPIPE)
     * while the delegate works: the removal keeps waiting and succeeds. */
    unsigned traced=traces;
    registered=1;keep_key=1;delegate=3;pauses=newer_calls=0;check_fail=2;check_error=-EPIPE;
    link_file("/Windows/Desktop/Zulu.lnk","Zulu","C:\\Programs\\Win\\APP.EXE","");
    i=find("Zulu Win32");assert(!cp_program_remove(&store,&entries[i]));
    assert(pauses==3 && !registered && !check_fail && !exists("/Windows/Desktop/Zulu.lnk") && traces==traced+1);
    /* After the delegate: unanswered checks are asked again, bounded. */
    registered=0;keep_key=0;delegate=0;pauses=0;check_fail=3;
    link_file("/Windows/Desktop/Zulu.lnk","Zulu","C:\\Programs\\Win\\APP.EXE","");
    registered=1;i=find("Zulu Win32");assert(!cp_program_remove(&store,&entries[i]));
    assert(pauses==3 && !check_fail && !exists("/Windows/Desktop/Zulu.lnk"));
    /* A service that never answers: a real failure after the bound; the
     * program stays listed with its shortcuts, and a later Remove retries. */
    registered=1;keep_key=1;pauses=0;check_fail=1000;
    link_file("/Windows/Desktop/Zulu.lnk","Zulu","C:\\Programs\\Win\\APP.EXE","");
    i=find("Zulu Win32");assert(cp_program_remove(&store,&entries[i])==-EPIPE);
    assert(pauses==CP_PROGRAM_CHECK_RETRIES && registered && exists("/Windows/Desktop/Zulu.lnk"));
    check_fail=0;keep_key=0;i=find("Zulu Win32");assert(!cp_program_remove(&store,&entries[i]) && !registered && !exists("/Windows/Desktop/Zulu.lnk"));
    /* A lasting refusal is an answer: no wait. */
    registered=1;keep_key=1;pauses=0;check_fail=1;check_error=-EACCES;delegate=2;
    i=find("Zulu Win32");assert(cp_program_remove(&store,&entries[i])==-EACCES && !pauses);
    check_fail=0;check_error=-EPIPE;delegate=0;keep_key=0;registered=1;
    assert(cp_program_transient(-EPIPE) && cp_program_transient(-ETIMEDOUT) && !cp_program_transient(-EACCES) && !cp_program_transient(-EIO));
    puts("PASS fx-acc12 unanswered registry checks during and after a delegated uninstaller wait (bounded); a lasting failure keeps the program listed and a retry removes it");
    /* fx-accuninst 6: serial inventory records. The summary is written for
     * every adopted scan; entries only when the listed set changed. */
    struct cp_program_store recorder=store;recorder.log=capture;uint32_t digest=0;
    int count=cp_program_list(&store,entries,96);assert(count>0);
    cp_program_report(&recorder,entries,count,&digest);
    char expect[160];snprintf(expect,sizeof(expect),"[control] programs count=%d more=0 removable=",count);
    assert(!strncmp(captured,expect,strlen(expect)) && strstr(captured," result=0\n") && captured_lines==(unsigned)count+1);
    /* fx-sshchk decision 1: the CiukiOS system parts are CiukiOS Setup components, never rows here */
    assert(strstr(captured,"[control] program index=0 kind=") && !strstr(captured," name=System fonts\n") && !strstr(captured," name=CiukiDOS kernel\n"));
    assert(strstr(captured,"kind=win32 protected=0 size_kb=5 name=Zulu Win32\n"));
    captured[0]=0;captured_lines=0;cp_program_report(&recorder,entries,count,&digest);assert(captured_lines==1);
    registered=0;count=cp_program_list(&store,entries,96);
    captured[0]=0;captured_lines=0;cp_program_report(&recorder,entries,count,&digest);
    assert(captured_lines==(unsigned)count+1 && !strstr(captured,"Zulu Win32"));
    captured[0]=0;captured_lines=0;cp_program_report(&recorder,entries,-EIO,&digest);
    assert(captured_lines==1 && strstr(captured,"count=0 more=0 removable=0 digest=00000000 dos=2 result=-5\n"));
    assert(!strcmp(cp_program_kind(DESK_PROGRAM_GAME),"bundled-dos") && !strcmp(cp_program_package(2),"doom-shareware") && !cp_program_package(6));
    puts("PASS fx-accuninst inventory records: one summary per scan, entries when the list changed, bounded lines");
    /* fx-accuninst G1: the DOS Box programs are listed (the user's own, never
     * locked), removed through the kernel transaction, and their DOS Box
     * shortcuts (dosbox with a C:\GAME\<name> argument) go with them; a
     * host shortcut of the same spelling stays. */
    i=find("CIUKTEST (MS-DOS program)");
    assert(entries[i].kind==DESK_PROGRAM_DOSC && entries[i].disk_bytes==96u*1024u && !entries[i].no_remove &&
           !strcmp(entries[i].key,"DOSC/CIUKTEST") && !strcmp(entries[i].location,"dosc:C:\\GAME\\CIUKTEST"));
    assert(store.dos_state==2);
    find("SECOND (MS-DOS program)");
    link_file("/Windows/Desktop/Ciuktest.lnk","Ciuktest","/Programs/dosbox","--name=Ciuktest C:\\GAME\\CIUKTEST\\CIUKTEST.COM");
    link_file("/Windows/Start Menu/Programs/Second.lnk","Second","/Programs/dosbox","C:\\GAME\\SECOND\\RUN.BAT");
    link_file("/Windows/Desktop/HostGame.lnk","Host game","C:\\GAME\\CIUKTEST\\SETUP.EXE","");
    i=find("CIUKTEST (MS-DOS program)");
    int begun=cp_program_remove_begin(&store,&entries[i]);
    assert(!begun && dos_removes==1 && !strcmp(dos_removed,"CIUKTEST") && exists("/Windows/Desktop/Ciuktest.lnk")); /* begin: no shortcut work */
    unsigned before_saves=saves;
    assert(!cp_program_remove_finish(&store,&entries[i],begun) && saves>before_saves);
    assert(!exists("/Windows/Desktop/Ciuktest.lnk") && exists("/Windows/Start Menu/Programs/Second.lnk") && exists("/Windows/Desktop/HostGame.lnk"));
    assert(strstr(logged,"[control] remove name=CIUKTEST (MS-DOS program) kind=dos-c result=0"));
    int listed=cp_program_list(&store,entries,96);
    for(int k=0;k<listed;k++)assert(strcmp(entries[k].name,"CIUKTEST (MS-DOS program)"));
    struct desk_uninstall_entry forged=entries[find("SECOND (MS-DOS program)")];strcpy(forged.key,"DOSC/");
    assert(cp_program_remove(&store,&forged)==-EINVAL && dos_removes==1);
    /* A DOS window holding the DOS Box C: hides its programs; the rest stays. */
    file("/Programs/StayNative","\177ELF",4);   /* fx-sshchk decision 1: the protected rows no longer keep the list non-empty */
    dos_state=-EBUSY;listed=cp_program_list(&store,entries,96);
    assert(listed>0 && store.dos_state==-EBUSY);
    int stayed=0;for(int k=0;k<listed;k++){assert(entries[k].kind!=DESK_PROGRAM_DOSC);stayed+=!strcmp(entries[k].name,"StayNative");}
    assert(stayed==1);
    assert(!strcmp(cp_program_kind(DESK_PROGRAM_DOSC),"dos-c"));
    puts("PASS fx-accuninst DOS Box programs: listed, removed by the kernel transaction with their DOS Box shortcuts, hidden while a DOS window holds C:");
    /* fx-layout L5: a native session. The shortcut folders are the native
     * All Users folders (C:\\CiukiOS\\Shared\\Start Menu\\Programs, ...\\Desktop)
     * and the user's own (C:\\CiukiOS\\Users\\<name>\\Start Menu\\Programs,
     * ...\\Desktop); another user's profile and the layout-0 personal
     * folders are not this session's. */
    dos_state=0;store.profile="/CiukiOS/Users/Alice";
    static const char *const native_dirs[]={"/CiukiOS","/CiukiOS/Shared","/CiukiOS/Shared/Start Menu","/CiukiOS/Shared/Start Menu/Programs",
        "/CiukiOS/Shared/Start Menu/Programs/Native Group","/CiukiOS/Shared/Start Menu/Programs/StartUp","/CiukiOS/Shared/Desktop",
        "/CiukiOS/Users","/CiukiOS/Users/Alice","/CiukiOS/Users/Alice/Start Menu","/CiukiOS/Users/Alice/Start Menu/Programs",
        "/CiukiOS/Users/Alice/Start Menu/Programs/Mine","/CiukiOS/Users/Alice/Desktop","/CiukiOS/Users/Bob","/CiukiOS/Users/Bob/Desktop",
        "/Games/NativeGame"};
    for(unsigned k=0;k<sizeof(native_dirs)/sizeof(*native_dirs);k++){snprintf(dir,sizeof(dir),"%s%s",store.root,native_dirs[k]);assert(!mkdir(dir,0700) || errno==EEXIST);}
    file("/Games/NativeGame/RUN.BAT","@echo off\r\n",11);
    link_file("/CiukiOS/Shared/Start Menu/Programs/Native Group/Play.lnk","Native game","C:\\Games\\NativeGame\\RUN.BAT","");
    link_file("/CiukiOS/Shared/Start Menu/Programs/StartUp/Native.lnk","Native game","C:\\Games\\NativeGame\\RUN.BAT","");
    link_file("/CiukiOS/Shared/Desktop/Native.lnk","Native game","C:\\Games\\NativeGame\\RUN.BAT","");
    link_file("/CiukiOS/Shared/Desktop/Kept.lnk","Kept","C:\\Games\\Elsewhere\\RUN.BAT","");
    link_file("/CiukiOS/Users/Alice/Start Menu/Programs/Mine/Play.lnk","Native game","C:\\Games\\NativeGame\\RUN.BAT","");
    link_file("/CiukiOS/Users/Alice/Desktop/Native.lnk","Native game","C:\\Games\\NativeGame\\RUN.BAT","");
    link_file("/CiukiOS/Users/Bob/Desktop/Native.lnk","Native game","C:\\Games\\NativeGame\\RUN.BAT","");
    link_file("/Windows/Profiles/u000003e8/Documents/Desktop/Native.lnk","Native game","C:\\Games\\NativeGame\\RUN.BAT","");
    listed=cp_program_list(&store,entries,96);unsigned native_rows=0;
    for(int k=0;k<listed;k++)if(!strcmp(entries[k].name,"Native game"))native_rows++;
    assert(native_rows==1); /* one program, however many shortcut folders name it */
    i=find("Native game");assert(entries[i].kind==DESK_PROGRAM_DOS && !entries[i].system_component && !strcmp(entries[i].location,"/Games/NativeGame"));
    assert(!cp_program_remove(&store,&entries[i]) && !exists("/Games/NativeGame"));
    assert(!exists("/CiukiOS/Shared/Start Menu/Programs/Native Group") && !exists("/CiukiOS/Users/Alice/Start Menu/Programs/Mine"));
    assert(!exists("/CiukiOS/Shared/Desktop/Native.lnk") && !exists("/CiukiOS/Users/Alice/Desktop/Native.lnk"));
    assert(exists("/CiukiOS/Shared/Start Menu/Programs/StartUp") && !exists("/CiukiOS/Shared/Start Menu/Programs/StartUp/Native.lnk"));
    assert(exists("/CiukiOS/Shared/Desktop/Kept.lnk") && exists("/CiukiOS/Shared/Start Menu/Programs") && exists("/CiukiOS/Users/Alice/Start Menu/Programs"));
    assert(exists("/CiukiOS/Users/Bob/Desktop/Native.lnk") && exists("/Windows/Profiles/u000003e8/Documents/Desktop/Native.lnk"));
    puts("PASS fx-layout Add/Remove on a native session: native All Users and personal shortcut folders, emptied groups removed, other profiles untouched");
    fflush(stdout);return 0;
}
