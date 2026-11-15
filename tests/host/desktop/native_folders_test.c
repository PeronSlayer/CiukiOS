/* fx-layout L5: the shell's folder-ID helpers (apps/desktop/profile.h,
 * customize.h, customize_io.h, startup.h, personal_dir.h, libdeskui
 * recent.c and folder_labels.h) on a layout-0 session, on a profile-less
 * process and on a native session. Layout 0 must return the literals the
 * consumers used before fx-layout, byte for byte.
 * SPDX-License-Identifier: MIT */
#include "customize_io.h"
#include "startup.h"
#include "personal_dir.h"
#include "../libdeskui/recent.h"
#include "../libdeskui/folder_labels.h"
#define CHECK(x) do { checks++; if(!(x)) { fprintf(stderr,"%s:%d: %s\n",__FILE__,__LINE__,#x); abort(); } } while(0)
static unsigned checks;
static void session(const char *root,const char *home)
{
    if(root) { setenv("USERPROFILE",root,1); setenv("CIUKI_PROFILE",root,1); } else { unsetenv("USERPROFILE"); unsetenv("CIUKI_PROFILE"); }
    if(home) setenv("HOME",home,1); else unsetenv("HOME");
    unsetenv("TMPDIR");
}
static int is(const char *a,const char *b) { if(!a || strcmp(a,b)) { fprintf(stderr,"got %s, expected %s\n",a ? a : "(null)",b); return 0; } return 1; }
int main(int argc,char **argv)
{
    char a[300],b[300],c[300];
    /* 1. No profile (bootstrap desktop, SYSTEM tools): the layout-0 machine folders. */
    session(NULL,NULL);
    CHECK(!profile_root_path() && !profile_native(profile_root_path()));
    CHECK(is(sh_start_folder(),"/Windows/Start Menu") && is(sh_programs_folder(),"/Windows/Start Menu/Programs"));
    CHECK(is(sh_desktop_folder(),"/Documents/Desktop"));
    CHECK(is(sh_quick_folder(a,sizeof(a)),"/Windows/Application Data/Microsoft/Internet Explorer/Quick Launch"));
    CHECK(is(sh_links_folder(a,sizeof(a)),"/Windows/Favorites/Links"));
    CHECK(is(desk_startup_folder(),"/WINDOWS/Start Menu/Programs/StartUp"));
    CHECK(is(sh_recent_path(a,sizeof(a)),"/Documents/recent.lst"));
    CHECK(!du_recent_file(a,sizeof(a)) && is(a,"/Documents/recent.lst"));
    sh_favorites_path(a,sizeof(a)); CHECK(is(a,"/Windows/Favorites"));
    profile_child(a,sizeof(a),"Desktop"); CHECK(is(a,"/Documents/Desktop"));
    profile_child(a,sizeof(a),"Pictures"); CHECK(is(a,"/Documents/Pictures"));
    profile_pictures(a,sizeof(a),NULL); CHECK(is(a,"/Documents/Pictures"));
    CHECK(is(profile_machine_folder(45,"/system"),"/system") && is(profile_common_folder(34),"/Documents/Desktop"));
    CHECK(!profile_location(5,a,sizeof(a)) && !profile_appdata(a,sizeof(a),"x",1) && !profile_folder_id("/CiukiOS/Users"));
    CHECK(is(profile_location(36,a,sizeof(a)),"/Windows/Start Menu/Programs"));
    CHECK(is(profile_temp(),"/tmp"));
    /* 2. A layout-0 profile session: unchanged spellings. */
    session("/Windows/Profiles/u00000003","/Windows/Profiles/u00000003/Documents");
    CHECK(is(profile_root_path(),"/Windows/Profiles/u00000003") && !profile_native(profile_root_path()));
    CHECK(is(sh_start_folder(),"/Windows/Start Menu") && is(sh_programs_folder(),"/Windows/Start Menu/Programs"));
    CHECK(is(sh_desktop_folder(),"/Documents/Desktop") && is(desk_startup_folder(),"/WINDOWS/Start Menu/Programs/StartUp"));
    CHECK(is(sh_quick_folder(a,sizeof(a)),"/Windows/Application Data/Microsoft/Internet Explorer/Quick Launch"));
    CHECK(is(sh_links_folder(a,sizeof(a)),"/Windows/Favorites/Links"));
    CHECK(is(sh_recent_path(a,sizeof(a)),"/Windows/Profiles/u00000003/Documents/recent.lst"));
    CHECK(!du_recent_file(a,sizeof(a)) && is(a,"/Windows/Profiles/u00000003/Documents/recent.lst"));
    sh_favorites_path(a,sizeof(a)); CHECK(is(a,"/Windows/Profiles/u00000003/Favorites"));
    profile_child(a,sizeof(a),"Desktop"); CHECK(is(a,"/Windows/Profiles/u00000003/Documents/Desktop"));
    profile_child(a,sizeof(a),"Music"); CHECK(is(a,"/Windows/Profiles/u00000003/Documents/Music"));
    profile_child(a,sizeof(a),"Backup/Reports"); CHECK(is(a,"/Windows/Profiles/u00000003/Documents/Backup/Reports"));
    profile_pictures(a,sizeof(a),"/Windows/Profiles/u00000003/Documents"); CHECK(is(a,"/Windows/Profiles/u00000003/Documents/Pictures"));
    CHECK(profile_appdata(a,sizeof(a),"CiukiOS/Files/navigation.dat",1) && is(a,"/Windows/Profiles/u00000003/Application Data/CiukiOS/Files/navigation.dat"));
    CHECK(profile_appdata(a,sizeof(a),"x",0) && is(a,"/Windows/Profiles/u00000003/Local Settings/Application Data/x"));
    CHECK(profile_folder(a,sizeof(a),"Start Menu/Programs") && is(a,"/Windows/Profiles/u00000003/Start Menu/Programs"));
    CHECK(profile_folder(a,sizeof(a),"Documents/Desktop") && is(a,"/Windows/Profiles/u00000003/Documents/Desktop"));
    CHECK(is(profile_location(5,a,sizeof(a)),"/Windows/Profiles/u00000003/Documents/Desktop"));
    CHECK(is(profile_location(25,a,sizeof(a)),"/Windows/Profiles/u00000003/SendTo") && !profile_location(11,a,sizeof(a)));
    CHECK(is(profile_temp(),"/Windows/Profiles/u00000003/Local Settings/Temp"));
    CHECK(is(profile_machine_folder(45,"/system"),"/system") && is(profile_machine_child(44,"x","/legacy/x",a,sizeof(a)),"/legacy/x"));
    /* No label is shown for any path of a layout-0 session. */
    CHECK(!profile_folder_id("/Windows/Profiles/u00000003/Documents") && !profile_folder_id("/CiukiOS/Users") && !profile_folder_id("/Documents"));
    /* 3. A native session: every shell folder by its contract ID. */
    session("/CiukiOS/Users/Alice","/CiukiOS/Users/Alice/Documents");
    CHECK(is(profile_root_path(),"/CiukiOS/Users/Alice") && profile_native(profile_root_path()));
    CHECK(is(sh_start_folder(),"/CiukiOS/Shared/Start Menu") && is(sh_programs_folder(),"/CiukiOS/Shared/Start Menu/Programs"));
    CHECK(is(sh_desktop_folder(),"/CiukiOS/Shared/Desktop") && is(desk_startup_folder(),"/CiukiOS/Shared/Start Menu/Programs/StartUp"));
    CHECK(is(sh_quick_folder(a,sizeof(a)),"/CiukiOS/Shared/AppData/Microsoft/Internet Explorer/Quick Launch"));
    CHECK(is(sh_links_folder(a,sizeof(a)),"/CiukiOS/Shared/Favorites/Links"));
    CHECK(is(sh_recent_path(a,sizeof(a)),"/CiukiOS/Users/Alice/Recent/recent.lst"));
    CHECK(!du_recent_file(a,sizeof(a)) && is(a,"/CiukiOS/Users/Alice/Recent/recent.lst"));
    sh_favorites_path(a,sizeof(a)); CHECK(is(a,"/CiukiOS/Users/Alice/Favorites"));
    profile_child(a,sizeof(a),"Desktop"); CHECK(is(a,"/CiukiOS/Users/Alice/Desktop"));
    profile_child(a,sizeof(a),"Pictures"); CHECK(is(a,"/CiukiOS/Users/Alice/Pictures"));
    profile_child(a,sizeof(a),"Music"); CHECK(is(a,"/CiukiOS/Users/Alice/Music"));
    profile_child(a,sizeof(a),"Videos/Clips"); CHECK(is(a,"/CiukiOS/Users/Alice/Videos/Clips"));
    profile_child(a,sizeof(a),"Desktops"); CHECK(is(a,"/CiukiOS/Users/Alice/Documents/Desktops")); /* whole component only */
    profile_child(a,sizeof(a),"Backup/Reports"); CHECK(is(a,"/CiukiOS/Users/Alice/Documents/Backup/Reports"));
    profile_pictures(a,sizeof(a),"/CiukiOS/Users/Alice/Documents"); CHECK(is(a,"/CiukiOS/Users/Alice/Pictures"));
    CHECK(profile_appdata(a,sizeof(a),"CiukiOS/Files/navigation.dat",1) && is(a,"/CiukiOS/Users/Alice/AppData/Roaming/CiukiOS/Files/navigation.dat"));
    CHECK(profile_appdata(a,sizeof(a),"x",0) && is(a,"/CiukiOS/Users/Alice/AppData/Local/x") && !profile_appdata(a,30,"x",0));
    CHECK(profile_folder(a,sizeof(a),"Start Menu/Programs") && is(a,"/CiukiOS/Users/Alice/Start Menu/Programs"));
    CHECK(profile_folder(a,sizeof(a),"Documents/Desktop") && is(a,"/CiukiOS/Users/Alice/Desktop"));
    CHECK(profile_folder(a,sizeof(a),"Start Menu/Programs/StartUp") && is(a,"/CiukiOS/Users/Alice/Start Menu/Programs/StartUp"));
    CHECK(is(profile_temp(),"/CiukiOS/Users/Alice/AppData/Local/Temp"));
    static const struct { uint32_t id; const char *path; } personal[]={
        {4,""},{5,"/Desktop"},{6,"/Documents"},{7,"/Documents/Saves"},{8,"/Pictures"},{9,"/Music"},{10,"/Videos"},{11,"/Downloads"},
        {12,"/Start Menu"},{13,"/Start Menu/Programs"},{14,"/Start Menu/Programs/StartUp"},{16,"/AppData/Roaming"},{17,"/AppData/Local"},
        {18,"/AppData/Local/Temp"},{23,"/Favorites"},{24,"/Recent"},{25,"/SendTo"},{26,"/Templates"},{29,"/Settings"},
        {30,"/Settings/Registry"},{32,"/Settings/DOS"}};
    for(unsigned i=0;i<sizeof(personal)/sizeof(*personal);i++) {
        snprintf(b,sizeof(b),"/CiukiOS/Users/Alice%s",personal[i].path);
        CHECK(is(profile_location(personal[i].id,a,sizeof(a)),b));
        CHECK(profile_folder_id(b)==personal[i].id);
        for(char *p=b;*p;p++) if(*p>='a' && *p<='z') *p-=32;       /* FAT: without case */
        CHECK(profile_folder_id(b)==personal[i].id);
    }
    static const struct { uint32_t id; const char *path; } machine[]={
        {33,"/CiukiOS/Shared"},{34,"/CiukiOS/Shared/Desktop"},{35,"/CiukiOS/Shared/Start Menu"},{36,"/CiukiOS/Shared/Start Menu/Programs"},
        {37,"/CiukiOS/Shared/Start Menu/Programs/StartUp"},{38,"/CiukiOS/Shared/Documents"},{42,"/CiukiOS/Shared/Favorites"},
        {44,"/CiukiOS/Shared/AppData"},{45,"/CiukiOS/System"},{85,"/Programs"},{88,"/RECYCLER"}};
    for(unsigned i=0;i<sizeof(machine)/sizeof(*machine);i++) {
        CHECK(is(profile_location(machine[i].id,a,sizeof(a)),machine[i].path) && profile_folder_id(machine[i].path)==machine[i].id);
        CHECK(is(profile_machine_folder(machine[i].id,"/legacy"),machine[i].path));
    }
    CHECK(profile_folder_id("/CiukiOS/Users")==3 && !profile_folder_id("/CiukiOS/Users/Bob/Documents") &&
          !profile_folder_id("/CiukiOS/Users/Alice/Documents/Work") && !profile_folder_id("/Games") && !profile_folder_id(NULL));
    CHECK(!profile_location(5,a,10) && !profile_location(3,a,sizeof(a)) && !profile_location(99,a,sizeof(a)));
    CHECK(is(profile_machine_child(44,"x/y","/legacy/x",a,sizeof(a)),"/CiukiOS/Shared/AppData/x/y") &&
          is(profile_machine_child(44,"x/y","/legacy/x",a,12),"/legacy/x"));
    /* Labels: English display names of the contract table; none for other IDs. */
    CHECK(is(du_folder_label(profile_folder_id("/CiukiOS/Users/Alice/Documents/Saves")),"Saved games"));
    CHECK(is(du_folder_label(profile_folder_id("/CiukiOS/Users/Alice/Start Menu")),"Start Menu"));
    CHECK(is(du_folder_label(3),"Users") && is(du_folder_label(33),"Shared") && is(du_folder_label(45),"System") && is(du_folder_label(85),"Programs"));
    CHECK(!du_folder_label(0) && !du_folder_label(4) && !du_folder_label(88) && !du_folder_label(30));
    /* 4. Stored-path shapes of either layout. */
    CHECK(is(profile_path_tail("/Windows/Profiles/u00000003/Settings/x"),"/Settings/x") && is(profile_path_tail("/ciukios/users/Alice"),""));
    CHECK(is(profile_path_tail("/CiukiOS/Users/Alice/Desktop"),"/Desktop"));
    CHECK(!profile_path_tail("/CiukiOS/Users/") && !profile_path_tail("/CiukiOS/Users/../x") && !profile_path_tail("/CiukiOS/Shared/x") &&
          !profile_path_tail("/Windows/Profiles") && !profile_path_tail(NULL));
    CHECK(desk_session_handoff("/CiukiOS/Users/Alice/Settings/drag-1","drag-") && desk_session_handoff("/Windows/Profiles/u00000003/Settings/drag-1","drag-"));
    CHECK(!desk_session_handoff("/CiukiOS/Users/Alice/Documents/drag-1","drag-") && !desk_session_handoff("/CiukiOS/Users/Alice/Settings/x/drag-1","drag-") &&
          !desk_session_handoff("/CiukiOS/Users/../Settings/drag-1","drag-") && !desk_session_handoff("/CiukiOS/Shared/Settings/drag-1","drag-"));
    /* 5. A root that only resembles a native profile is no profile at all. */
    session("/CiukiOS/Users/Alice/x","/CiukiOS/Users/Alice/x/Documents");
    CHECK(!profile_root_path() && is(sh_programs_folder(),"/Windows/Start Menu/Programs"));
    session("/CiukiOS/Users/CON","/CiukiOS/Users/CON/Documents");
    CHECK(!profile_root_path());
    /* 6. The labels in Italian, from the production catalog the driver
     *    compiled (scripts/l10n.py) through the production runtime. */
    (void)c;
    if(argc==2) {
        session("/CiukiOS/Users/Alice","/CiukiOS/Users/Alice/Documents");
        ciuki_intl_set_directory(argv[1]); CHECK(!ciuki_intl_set_language("it"));
        static const struct { const char *path,*label; } italian[]={
            {"/CiukiOS/Users/Alice/Desktop","Desktop"},{"/CiukiOS/Users/Alice/Documents","Documenti"},
            {"/CiukiOS/Users/Alice/Pictures","Immagini"},{"/CiukiOS/Users/Alice/Music","Musica"},{"/CiukiOS/Users/Alice/Videos","Video"},
            {"/CiukiOS/Users/Alice/Downloads","Download"},{"/CiukiOS/Users/Alice/Favorites","Preferiti"},
            {"/CiukiOS/Users/Alice/Start Menu","Menu Start"},{"/CiukiOS/Users/Alice/Start Menu/Programs","Programmi"},
            {"/CiukiOS/Users/Alice/Documents/Saves","Salvataggi"},{"/CiukiOS/Users","Utenti"},{"/CiukiOS/Shared","Condivisi"},
            {"/CiukiOS/System","Sistema"},{"/CiukiOS/Shared/Documents","Documenti"},{"/Programs","Programmi"}};
        for(unsigned i=0;i<sizeof(italian)/sizeof(*italian);i++) CHECK(is(du_folder_label(profile_folder_id(italian[i].path)),italian[i].label));
        CHECK(!ciuki_intl_set_language("en")); CHECK(is(du_folder_label(6),"Documents"));
        puts("PASS fx-layout folder labels in Italian from the libdeskui catalog");
    }
    printf("PASS fx-layout native shell folders: layout-0 literals, profile-less defaults, native IDs, labels, shapes; checks=%u\n",checks);
    return 0;
}
