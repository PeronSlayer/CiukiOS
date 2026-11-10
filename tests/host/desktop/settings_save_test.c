/* SPDX-License-Identifier: MIT
 * fx-settings-save: a standard user's session saves every per-user Control
 * Panel setting without any write right on the machine folders, and reads
 * them back after a simulated logoff and logon. Layout (argv[1]):
 *   machine/Registry        the machine registry folder (REG_DIRECTORY)
 *   machine/settings        the machine settings folder (/system/settings)
 *   profile/Settings        <profile>/Settings, desktop.cfg beside Desktop.reg
 * The machine folders are made read-only (mode 0555), as the kernel's
 * POLICY_SECRET / POLICY_PROGRAM classes are for a standard user, and their
 * listings and contents are compared before and after: nothing may change.
 * The Control Panel's process sees CIUKI_SETTINGS (the desktop passes it to
 * every program it starts); the session desktop sees CIUKI_PROFILE_SETTINGS
 * (the kernel generates it for LOGON's launch). */
#include <unistd.h>
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "sound_storage.h"
#include "personal_dir.h"
#include "internet_options.h"
static const char *machine_internet;
#undef INTERNET_OPTIONS_PATH
#define INTERNET_OPTIONS_PATH machine_internet   /* the machine file, in the fixture */
#include "internet_storage.h"
#define CP_WIDTH 560
#define CP_HEIGHT 436
#include "panel_geometry.h"
#include "../../../sdk/libciuki/regional_file.h"
#include <ciuki/devices.h>
int ciuki_devices(struct ciuki_devices_info *s) { (void)s;errno=ENODEV;return -1; }

#define CHECK(x) do { if (!(x)) { fprintf(stderr,"%s:%d: CHECK(%s) errno=%d\n",__FILE__,__LINE__,#x,errno); exit(1); } } while (0)
static char root[512], machine_reg[600], machine_cfg[600], schemes_machine[600], profile[600], settings_dir[700], settings[760];

static void put(const char *path,const char *text)
{ FILE *f=fopen(path,"wb"); CHECK(f && fputs(text,f)>=0 && !fclose(f)); }
static int exists(const char *path) { struct stat st; return !stat(path,&st); }
/* A fingerprint of every machine file: names, sizes and bytes. */
static unsigned long fingerprint(const char *dir)
{
    unsigned long h=5381; DIR *d=opendir(dir); CHECK(d); struct dirent *e;
    char names[64][256]; unsigned n=0;
    while ((e=readdir(d))) if (e->d_name[0]!='.' || (e->d_name[1] && strcmp(e->d_name,".."))) { CHECK(n<64); snprintf(names[n++],256,"%s",e->d_name); }
    closedir(d);
    for (unsigned i=1;i<n;i++) for (unsigned j=i;j && strcmp(names[j-1],names[j])>0;j--) { char t[256]; strcpy(t,names[j]); strcpy(names[j],names[j-1]); strcpy(names[j-1],t); }
    for (unsigned i=0;i<n;i++) {
        char path[1200]; snprintf(path,sizeof(path),"%s/%s",dir,names[i]);
        for (const char *p=names[i];*p;p++) h=h*33+(unsigned char)*p;
        struct stat st; CHECK(!stat(path,&st));
        if (S_ISDIR(st.st_mode)) { h=h*33+fingerprint(path); continue; }
        FILE *f=fopen(path,"rb"); CHECK(f); int c; while ((c=fgetc(f))!=EOF) h=h*33+(unsigned)c; fclose(f);
    }
    return h;
}
static void lock_tree(const char *dir,mode_t mode)
{
    DIR *d=opendir(dir); CHECK(d); struct dirent *e;
    while ((e=readdir(d))) {
        if (!strcmp(e->d_name,".") || !strcmp(e->d_name,"..")) continue;
        char path[1200]; snprintf(path,sizeof(path),"%s/%s",dir,e->d_name);
        struct stat st; CHECK(!stat(path,&st));
        if (S_ISDIR(st.st_mode)) lock_tree(path,mode); else CHECK(!chmod(path,mode&0666));
    }
    closedir(d); CHECK(!chmod(dir,mode));
}
static void control_panel_session(void)
{ unsetenv("CIUKI_PROFILE_SETTINGS"); CHECK(!setenv("CIUKI_SETTINGS",settings,1)); }
static void desktop_session(void)
{ unsetenv("CIUKI_SETTINGS"); CHECK(!setenv("CIUKI_PROFILE_SETTINGS",settings,1)); }

int main(int argc,char **argv)
{
    CHECK(argc==2 && strlen(argv[1])<300);
    setvbuf(stdout,NULL,_IONBF,0);
    unsetenv("CIUKI_PROFILE_SETTINGS"); unsetenv("CIUKI_SETTINGS"); unsetenv("USERPROFILE");
    snprintf(root,sizeof(root),"%s",argv[1]);
    char machine[520]; snprintf(machine,sizeof(machine),"%s/machine",root);
    snprintf(machine_reg,sizeof(machine_reg),"%s/Registry",machine);
    snprintf(machine_cfg,sizeof(machine_cfg),"%s/settings",machine);
    snprintf(schemes_machine,sizeof(schemes_machine),"%s/sound-schemes",machine_cfg);
    snprintf(profile,sizeof(profile),"%s/profile",root);
    snprintf(settings_dir,sizeof(settings_dir),"%s/Settings",profile);
    snprintf(settings,sizeof(settings),"%s/desktop.cfg",settings_dir);
    CHECK(!mkdir(machine,0755) && !mkdir(machine_reg,0755) && !mkdir(machine_cfg,0755) && !mkdir(schemes_machine,0755));
    CHECK(!mkdir(profile,0700) && !mkdir(settings_dir,0700));

    /* ---- machine state an administrator or an earlier release left ---- */
    char scheme_cfg[700], legacy_cfg[700], internet[700], desktop_machine[700];
    snprintf(scheme_cfg,sizeof(scheme_cfg),"%s/scheme.cfg",machine_cfg);
    snprintf(legacy_cfg,sizeof(legacy_cfg),"%s/sounds.cfg",machine_cfg);
    snprintf(internet,sizeof(internet),"%s/internet.cfg",machine_cfg); machine_internet=internet;
    snprintf(desktop_machine,sizeof(desktop_machine),"%s/desktop.cfg",machine_cfg);
    put(scheme_cfg,"enabled=1\nui_volume=80\n");
    struct reg_root *r=reg_open_root_at("Desktop",machine_reg); CHECK(r);
    CHECK(!reg_set_int32(r,"Desktop\\Sounds","Volume",44));   /* the machine-level copy to migrate */
    reg_close_root(r);
    struct sound_scheme shared; sound_defaults(&shared); shared.volume=20;
    CHECK(!sound_scheme_at(schemes_machine,SOUND_SCHEME_SAVE,"Classic",&shared));
    CHECK(!cp_geometry_save(machine_cfg,700,500));
    struct cp_internet_options io; internet_defaults(&io);
    strcpy(io.home,"http://machine.example/"); io.advisor=1; io.ratings[2]=1;
    CHECK(!internet_save_file(internet,&io));
    put(desktop_machine,"regional_locale=en_US\nregional_date=M/d/yy\nregional_currency=$\n");
    lock_tree(machine,0555);
    unsigned long before=fingerprint(machine);
    int enforced=geteuid()!=0;   /* root ignores the mode bits; the fingerprint still proves no write */

    /* ---- the Control Panel of a standard user's session ---- */
    control_panel_session();
    char dir[256]; CHECK(desk_personal_directory(dir,sizeof(dir)) && !strcmp(dir,settings_dir));
    /* Sounds: the machine-level copy is adopted on the first read, then the
     * user's scheme is saved (this failed: sounds.cpl was staged in the
     * machine registry folder, "The theme sound scheme could not be saved"). */
    struct sound_scheme s, loaded;
    CHECK(!sound_load_at(&s,scheme_cfg,legacy_cfg,machine_reg) && s.volume==44);
    char personal_root[800]; snprintf(personal_root,sizeof(personal_root),"%s/Desktop.reg",settings_dir);
    CHECK(exists(personal_root));
    s.volume=63; s.enabled=1; CHECK(!sound_assign(&s,SOUND_ERROR,"/Documents/Bark.wav"));
    CHECK(!sound_save_at(&s,machine_reg));
    /* Named schemes: the user's own beside the machine's. */
    char user_schemes[300]; CHECK(sound_scheme_user_directory(user_schemes,sizeof(user_schemes)));
    char names[SOUND_SCHEMES_MAX][SOUND_SCHEME_NAME];
    CHECK(sound_scheme_list_in(user_schemes,schemes_machine,names,SOUND_SCHEMES_MAX)==1 && !strcmp(names[0],"Classic"));
    CHECK(!sound_scheme_in(user_schemes,schemes_machine,SOUND_SCHEME_SAVE,"Kennel",&s));
    CHECK(sound_scheme_list_in(user_schemes,schemes_machine,names,SOUND_SCHEMES_MAX)==2 && !strcmp(names[0],"Classic") && !strcmp(names[1],"Kennel"));
    CHECK(!sound_scheme_in(user_schemes,schemes_machine,SOUND_SCHEME_LOAD,"Classic",&loaded) && loaded.volume==20);
    shared.volume=21; CHECK(!sound_scheme_in(user_schemes,schemes_machine,SOUND_SCHEME_SAVE,"Classic",&shared));   /* the user's own copy shadows it */
    CHECK(!sound_scheme_in(user_schemes,schemes_machine,SOUND_SCHEME_LOAD,"Classic",&loaded) && loaded.volume==21);
    CHECK(sound_scheme_list_in(user_schemes,schemes_machine,names,SOUND_SCHEMES_MAX)==2);
    CHECK(!sound_scheme_in(user_schemes,schemes_machine,SOUND_SCHEME_DELETE,"Classic",&loaded));   /* the user's copy */
    CHECK(!sound_scheme_in(user_schemes,schemes_machine,SOUND_SCHEME_LOAD,"Classic",&loaded) && loaded.volume==20);
    if (enforced) CHECK(sound_scheme_in(user_schemes,schemes_machine,SOUND_SCHEME_DELETE,"Classic",&loaded)==-EACCES);
    /* Control Panel window size: the machine copy is the starting point. */
    int w,h; cp_geometry_load(dir,machine_cfg,&w,&h); CHECK(w==700 && h==500);
    CHECK(!cp_geometry_save(dir,800,600));
    /* Internet Options: the user's own file, created from the machine's. */
    struct cp_internet_options mine; CHECK(!internet_load(INTERNET_OPTIONS_PATH,&mine));
    CHECK(!strcmp(mine.home,"http://machine.example/") && mine.advisor==1 && mine.ratings[2]==1);
    char user_internet[800]; snprintf(user_internet,sizeof(user_internet),"%s/internet.cfg",settings_dir); CHECK(exists(user_internet));
    strcpy(mine.home,"http://ciuki.example/"); mine.history_days=7; mine.cookies[3]=0;
    CHECK(!internet_save(INTERNET_OPTIONS_PATH,&mine));
    /* Content Advisor stays a machine policy: a change needs the machine
     * file, which a standard user may not write. */
    struct cp_internet_options advisor=mine; advisor.advisor=0;
    if (enforced) CHECK(internet_save(INTERNET_OPTIONS_PATH,&advisor)==-1 && errno==EACCES);
    /* Regional settings: the session file overrides the machine defaults. */
    FILE *f=fopen(settings,"ab"); CHECK(f && fputs("regional_locale=en_US\nregional_date=yyyy-MM-dd\n",f)>=0 && !fclose(f));
    struct regional region; reg_session_region(&region,desktop_machine,reg_session_file());
    CHECK(!strcmp(region.value[REG_DATE],"yyyy-MM-dd") && !strcmp(region.value[REG_SYMBOL],"$"));
    /* Mixer levels from a program the desktop started: the personal root. */
    CHECK(!master_preference_save(machine_reg,31,32,0));

    /* ---- logoff, logon: the session desktop and a new Control Panel ---- */
    CHECK(fingerprint(machine)==before);
    unsetenv("CIUKI_SETTINGS"); unsetenv("CIUKI_PROFILE_SETTINGS");
    desktop_session();
    CHECK(!sound_load_at(&loaded,scheme_cfg,legacy_cfg,machine_reg));
    CHECK(!memcmp(&s,&loaded,sizeof(s)));   /* what the desktop's sound player plays */
    control_panel_session();
    CHECK(!sound_load_at(&loaded,scheme_cfg,legacy_cfg,machine_reg) && !memcmp(&s,&loaded,sizeof(s)));
    CHECK(sound_scheme_list_in(user_schemes,schemes_machine,names,SOUND_SCHEMES_MAX)==2 && !strcmp(names[1],"Kennel"));
    CHECK(!sound_scheme_in(user_schemes,schemes_machine,SOUND_SCHEME_LOAD,"Kennel",&loaded) && !memcmp(&s,&loaded,sizeof(s)));
    cp_geometry_load(dir,machine_cfg,&w,&h); CHECK(w==800 && h==600);
    struct cp_internet_options again; CHECK(!internet_load(INTERNET_OPTIONS_PATH,&again));
    CHECK(!strcmp(again.home,"http://ciuki.example/") && again.history_days==7 && !again.cookies[3] && again.advisor==1 && again.ratings[2]==1);
    desktop_session();
    reg_session_region(&region,desktop_machine,reg_session_file()); CHECK(!strcmp(region.value[REG_DATE],"yyyy-MM-dd"));
    r=reg_open_root_at("Desktop",settings_dir); CHECK(r);
    int32_t packed; unsigned left,right,mute;
    CHECK(!reg_get_int32(r,"Desktop\\Audio",CIUKI_MASTER_VALUE,&packed) && ciuki_master_unpack(packed,&left,&right,&mute) && left==31 && right==32);
    reg_close_root(r);
    CHECK(fingerprint(machine)==before);

    /* ---- another user starts from the machine values, not this user's ---- */
    char other[600], other_settings[700], other_cfg[760];
    snprintf(other,sizeof(other),"%s/other",root); snprintf(other_settings,sizeof(other_settings),"%s/Settings",other);
    snprintf(other_cfg,sizeof(other_cfg),"%s/desktop.cfg",other_settings);
    CHECK(!mkdir(other,0700) && !mkdir(other_settings,0700));
    unsetenv("CIUKI_PROFILE_SETTINGS"); CHECK(!setenv("CIUKI_SETTINGS",other_cfg,1));
    CHECK(!sound_load_at(&loaded,scheme_cfg,legacy_cfg,machine_reg) && loaded.volume==44 && strcmp(loaded.file[SOUND_ERROR],"/Documents/Bark.wav"));
    CHECK(!internet_load(INTERNET_OPTIONS_PATH,&again) && !strcmp(again.home,"http://machine.example/"));
    char other_dir[256]; CHECK(desk_personal_directory(other_dir,sizeof(other_dir)));
    cp_geometry_load(other_dir,machine_cfg,&w,&h); CHECK(w==700 && h==500);
    CHECK(fingerprint(machine)==before);

    /* ---- no session profile: the machine file is the only place ---- */
    CHECK(!setenv("CIUKI_SETTINGS","/system/settings/desktop.cfg",1));
    CHECK(!desk_personal_directory(dir,sizeof(dir)) && !reg_session_file());
    unsetenv("CIUKI_SETTINGS");
    lock_tree(machine,0755);
    printf("fx-settings-save: standard-user session saved sounds, named schemes, window size, Internet options, regional formats and mixer levels in its profile (machine folders %s and unchanged), read them back after logoff/logon, a second user starts from the machine defaults PASS\n",
           enforced ? "read-only" : "unchanged (root: modes not enforced)");
    return 0;
}
