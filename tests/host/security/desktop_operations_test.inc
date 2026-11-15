/* fx-deskbasics: the desktop's file operations as one session's desktop
 * performs them (apps/desktop/folder.c command_bind + folder_async.inc
 * folder_async_work): the merged view (desktop_union.h) lists the user's
 * Desktop and the All Users desktop; each command runs on a clone of the
 * view whose rows carry the physical paths and whose VFS is the physical
 * table, here the production native syscalls, retained-subject policy and
 * FAT of file_enforcement_test.c. One profile session per process, as on
 * CiukiOS: the per-user Undo/clipboard folder resolves once from
 * CIUKI_PROFILE_SETTINGS (apps/desktop/personal_dir.h).
 * Included by file_enforcement_test.c. SPDX-License-Identifier: MIT */
#include "../../../apps/desktop/desktop_union.h"
#include "../../../apps/desktop/profile_folders.h"
#include "../../../apps/files/operations.h"

static bool desk_exists_as(struct actor *a,const char *path)
{ struct fm_meta m; return !files_stat(a,path,&m); }
/* The logon repair's I/O over the Files table (the desktop binds POSIX). */
static int desk_kind(void *ctx,const char *path)
{
    struct fm_meta m; int e=files_stat(ctx,path,&m);
    return e==-ENOENT ? 0 : e ? e : m.type==FM_DIR ? 1 : -ENOTDIR;
}
static int desk_mkdir(void *ctx,const char *path) { return files_mkdir(ctx,path); }
static int profile_folders_repair(const struct fm_vfs *fs,const char *root)
{
    struct profile_folder_io io={fs->ctx,desk_kind,desk_mkdir};
    return profile_folders_repair_io(&io,root);
}

/* img53L: a layout-1 profile root (/CiukiOS/Users/<name>) is valid and gets
 * the native set (Desktop, Pictures, Music, Videos at the profile root,
 * AppData/Roaming); before the fix profile_root_valid refused it (-EINVAL),
 * so the logon repair and Files' recreate never ran on a native session. */
struct native_folder_io { char made[32][96]; unsigned count; };
static int native_kind(void *ctx,const char *path)
{
    struct native_folder_io *n=ctx;
    if (!strcmp(path,"/CiukiOS/Users/alice")) return 1;
    for (unsigned i=0;i<n->count;i++) if (!strcmp(n->made[i],path)) return 1;
    return 0;
}
static int native_mkdir(void *ctx,const char *path)
{ struct native_folder_io *n=ctx; if (n->count>=32) return -ENOSPC; snprintf(n->made[n->count++],96,"%s",path); return 0; }
static void test_profile_folders_native(void)
{
    struct native_folder_io n={0}; struct profile_folder_io io={&n,native_kind,native_mkdir};
    CHECK(profile_root_kind("/CiukiOS/Users/alice")==2 && profile_root_kind("/Windows/Profiles/u000003e8")==1);
    CHECK(!profile_root_valid("/CiukiOS/Users/../System") && !profile_root_valid("/CiukiOS/Users/a/b") &&
          !profile_root_valid("/CiukiOS/Users/"));
    CHECK(profile_folders_repair_io(&io,"/CiukiOS/Users/alice")==(int)PROFILE_NATIVE_SHELL_FOLDER_COUNT);
    bool pictures=false,nested=false,roaming=false;
    for (unsigned i=0;i<n.count;i++) {
        pictures|=!strcmp(n.made[i],"/CiukiOS/Users/alice/Pictures");
        roaming|=!strcmp(n.made[i],"/CiukiOS/Users/alice/AppData/Roaming");
        nested|=!strcmp(n.made[i],"/CiukiOS/Users/alice/Documents/Pictures");
    }
    CHECK(pictures && roaming && !nested);
    CHECK(!profile_folders_repair_io(&io,"/CiukiOS/Users/alice"));   /* idempotent */
    printf("img53L native profile repair=%u PASS\n",n.count);
}

static void test_desktop_session(struct actor *a,const char *home,int administrator)
{
    test_profile_folders_native();
    const char *who=administrator ? "administrator" : "standard";
    char settings[FM_PATH],documents[FM_PATH],desktop[FM_PATH],path[FM_PATH];
    snprintf(settings,sizeof(settings),"%s/Settings/desktop.cfg",home);
    snprintf(documents,sizeof(documents),"%s/Documents",home);
    snprintf(desktop,sizeof(desktop),"%s/Documents/Desktop",home);
    /* The kernel launch environment of a LOGON session (desk_logon_profile). */
    CHECK(!setenv("CIUKI_PROFILE",home,1) && !setenv("USERPROFILE",home,1) && !setenv("HOME",documents,1) &&
          !setenv("CIUKI_PROFILE_SETTINGS",settings,1));
    recycle_actor=a; rb_context_hook=recycle_context; rb_capacity_hook=recycle_capacity; recycle_managed=1;
    struct fm_vfs fs=files_policy_vfs(a);

    /* 1. Profile folders: an older profile carries only the first skeleton
     * (Documents, Documents/Desktop, Settings); the logon repair makes the
     * full Windows set as the user, who owns every one of them. */
    snprintf(path,sizeof(path),"%s/Documents/Pictures",home); CHECK(!desk_exists_as(a,path));
    int repaired=profile_folders_repair(&fs,home);
    printf("fx-deskbasics %s profile repair=%d\n",who,repaired); CHECK(repaired>0);
    for (unsigned i=0;i<PROFILE_SHELL_FOLDER_COUNT;i++) {
        snprintf(path,sizeof(path),"%s/%s",home,profile_shell_folders[i]);
        struct fm_meta meta; CHECK(!files_stat(a,path,&meta) && meta.type==FM_DIR);
        if (meta.owner_known) CHECK(meta.uid==security_subject_credential(a->p->subject)->uid);
    }
    CHECK(!profile_folders_repair(&fs,home));   /* idempotent */
    /* Files opens Pictures, Music and Videos (fm_navigate as the Files window does). */
    static const char *const media[]={"Documents/Pictures","Documents/Music","Documents/Videos"};
    for (unsigned i=0;i<3;i++) {
        struct fm_model *m=calloc(1,sizeof(*m)); CHECK(m); fm_init(m,&fs);
        snprintf(path,sizeof(path),"%s/%s",home,media[i]);
        int e=fm_navigate(m,path); printf("fx-deskbasics %s open %s=%d\n",who,media[i],e); CHECK(!e);
        fm_destroy(m); free(m);
    }
    /* A folder removed by the user is recreated at the next repair. */
    snprintf(path,sizeof(path),"%s/Documents/Pictures",home);
    CHECK(!files_rmdir(a,path) && profile_folders_repair(&fs,home)==1 && desk_exists_as(a,path));
    /* A standard user cannot create folders in another user's profile. */
    if (!administrator) CHECK(profile_folders_repair(&fs,ADMIN_HOME)==-EACCES);
    CHECK(profile_folders_repair(&fs,"/Windows/Profiles/../System")==-EINVAL);
    char start[FM_PATH]; snprintf(start,sizeof(start),"%s/Start Menu/Programs",home);
    const char *targets[]={FM_COMPUTER,documents,"/Documents/Desktop/Quake III Arena Demo",start,
        "/Windows/Start Menu/Programs","/Windows/Application Data/Microsoft/Internet Explorer/Quick Launch",FM_RECYCLE};
    for(unsigned i=0;i<sizeof(targets)/sizeof(*targets);i++) {
        struct fm_model *m=calloc(1,sizeof(*m)); CHECK(m); fm_init(m,&fs);
        CHECK(!fm_navigate(m,targets[i])); fm_destroy(m); free(m);
    }
    int lfd=sys_open(a,"/Documents/Desktop/Telegram.lnk",O_RDONLY); CHECK(lfd>=0);
    char link[16]; CHECK(sys_rw(a,lfd,false,link,sizeof(link))>0 && !sys_close(a,lfd));

#ifdef CIUKI_SHELL_POLICY
    extern void test_desktop_shell(const struct fm_vfs *, const char *, int);
    test_desktop_shell(&fs,home,administrator);
#else
    CHECK(!"desktop scenarios require the production shell build");
#endif
    rb_context_hook=NULL; rb_capacity_hook=NULL;
    printf("fx-deskbasics production desktop as %s user: full shell and policy matrix PASS\n",who);
}

static void desktop_layout(void)
{
    const char *dirs[]={"/System/Services","/Documents/Desktop","/Documents/Desktop/Quake III Arena Demo","/Windows/Start Menu","/Windows/Start Menu/Programs",
        "/Windows/Application Data","/Windows/Application Data/Microsoft","/Windows/Application Data/Microsoft/Internet Explorer",
        "/Windows/Application Data/Microsoft/Internet Explorer/Quick Launch",
        BOB_HOME "/Documents/Desktop",BOB_HOME "/Settings",ADMIN_HOME "/Documents/Desktop",ADMIN_HOME "/Settings"};
    for (unsigned i=0;i<sizeof(dirs)/sizeof(*dirs);i++) { int e=make_dir(dirs[i]); CHECK(!e || e==-EEXIST); }
    kernel_file("C:/Documents/Desktop/Leggimi.txt","shared readme");
    kernel_file("C:/Documents/Desktop/Telegram.lnk","CIUKILNK shared link");
    kernel_file("C:/Documents/Desktop/Quake III Arena Demo/witness.txt","protected bytes");
}
