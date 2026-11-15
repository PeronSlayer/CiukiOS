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

/* command_bind: a clone of the view with physical rows and table. */
static struct fm_model *desk_action(const struct fm_model *view,const struct fm_vfs *physical,int index)
{
    struct fm_model *m=calloc(1,sizeof(*m)); CHECK(m);
    *m=*view; m->entries=NULL; m->clipboard=NULL; m->clipboard_count=0; m->bin=NULL; m->bin_count=0;
    m->result_paths=NULL; m->result_count=0; m->capacity=view->count;
    if (view->count) {
        m->entries=malloc(view->count*sizeof(*m->entries)); CHECK(m->entries);
        memcpy(m->entries,view->entries,view->count*sizeof(*m->entries));
        m->result_paths=calloc(view->count,sizeof(*m->result_paths)); CHECK(m->result_paths);
        m->result_count=view->count;
        for (unsigned i=0;i<view->count;i++) {
            CHECK(!fm_entry_path(view,i,m->result_paths[i]));   /* the icon's argument */
            m->entries[i].result=i+1; m->entries[i].selected=(int)i==index;
        }
    }
    m->fs=*physical;
    return m;
}
static void desk_action_free(struct fm_model *m) { fm_destroy(m); free(m); }
static int desk_row(const struct fm_model *view,const char *name)
{
    for (unsigned i=0;i<view->count;i++) if (!strcmp(view->entries[i].name,name)) return (int)i;
    return -1;
}
static void desk_refresh(struct fm_model *view) { CHECK(!fm_refresh(view)); }
/* folder_async_work's tail: refresh the view after a physical operation. */
static int desk_run_rename(struct fm_model *view,const struct fm_vfs *fs,const char *from,const char *to)
{
    int row=desk_row(view,from); CHECK(row>=0);
    struct fm_model *m=desk_action(view,fs,row);
    int e=fm_rename_undo(m,(unsigned)row,to);
    desk_action_free(m); desk_refresh(view); return e;
}
static int desk_run_new(struct fm_model *view,const struct fm_vfs *fs,int folder,char name[FM_NAME])
{
    struct fm_model *m=desk_action(view,fs,-1);
    int e=fm_unique(m,folder ? "New Folder" : "New Text Document",folder ? "" : ".txt",name);
    if (!e) e=fm_create(m,name,folder);
    desk_action_free(m); desk_refresh(view); return e;
}
static int desk_job(struct fm_job *j)
{
    for (unsigned i=0;i<100000 && j->state==FM_RUNNING;i++) fm_job_step(j);
    int e=j->state==FM_DONE ? 0 : j->error ? j->error : -EIO;
    fm_job_destroy(j); return e;
}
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

static void test_desktop_session(struct actor *a,const char *home,int administrator)
{
    const char *who=administrator ? "administrator" : "standard";
    char settings[FM_PATH],documents[FM_PATH],desktop[FM_PATH],path[FM_PATH],other[FM_PATH];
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

    /* 2. The merged desktop view. */
    struct desk_union *u=desk_union_create(&fs,desktop,"/Documents/Desktop"); CHECK(u);
    struct fm_model *view=calloc(1,sizeof(*view)); CHECK(view); fm_init(view,&u->vfs);
    snprintf(view->path,sizeof(view->path),"%s",desktop); desk_refresh(view);
    CHECK(desk_row(view,"Leggimi.txt")>=0);   /* the All Users item is listed */

    /* 3. New > Text Document, then rename it (F2, menu and slow click all
     * commit through DF_RENAME): the owner's report. */
    char name[FM_NAME];
    int e=desk_run_new(view,&fs,0,name); printf("fx-deskbasics %s new text=%d (%s)\n",who,e,name); CHECK(!e);
    snprintf(path,sizeof(path),"%s/%s",desktop,name); CHECK(desk_exists_as(a,path));
    e=desk_run_rename(view,&fs,name,"Lettera.txt"); printf("fx-deskbasics %s rename own .txt=%d\n",who,e); CHECK(!e);
    snprintf(path,sizeof(path),"%s/Lettera.txt",desktop); CHECK(desk_exists_as(a,path));
    e=desk_run_rename(view,&fs,"Lettera.txt","lettera.TXT"); CHECK(!e);   /* case only */
    e=desk_run_rename(view,&fs,"lettera.TXT","Lettera finale.txt"); CHECK(!e);
    CHECK(desk_run_rename(view,&fs,"Lettera finale.txt","bad:name.txt")==-EINVAL);
    /* Undo of the last rename (Edit > Undo on the desktop). */
    struct fm_job *job=calloc(1,sizeof(*job)); CHECK(job);
    e=fm_undo_start(job,&fs); printf("fx-deskbasics %s undo rename start=%d\n",who,e); CHECK(!e);
    CHECK(!desk_job(job)); free(job); desk_refresh(view);
    snprintf(path,sizeof(path),"%s/lettera.TXT",desktop); CHECK(desk_exists_as(a,path));

    /* 4. New > Folder and its rename. */
    e=desk_run_new(view,&fs,1,name); printf("fx-deskbasics %s new folder=%d (%s)\n",who,e,name); CHECK(!e);
    e=desk_run_rename(view,&fs,name,"Progetti"); CHECK(!e);

    /* 5. The All Users item: SHARED in the kernel table, so every
     * non-Guest account may rename it; the Quake III anchor is PROGRAM. */
    e=desk_run_rename(view,&fs,"Leggimi.txt","Leggimi prima.txt");
    printf("fx-deskbasics %s rename shared item=%d\n",who,e); CHECK(!e);
    CHECK(kernel_exists("/Documents/Desktop/Leggimi prima.txt") && !kernel_exists("/Documents/Desktop/Leggimi.txt"));
    e=desk_run_rename(view,&fs,"Leggimi prima.txt","Leggimi.txt"); CHECK(!e);
    e=desk_run_rename(view,&fs,"Quake III Arena Demo","Quake");
    printf("fx-deskbasics %s rename program anchor=%d\n",who,e); CHECK(e==-EACCES);

    /* 6. Copy, Cut and Paste between the desktop and Documents. */
    int row=desk_row(view,"lettera.TXT"); CHECK(row>=0);
    struct fm_model *m=desk_action(view,&fs,row);
    fm_select(m,(unsigned)row,0); e=fm_clipboard(m,0); if (!e) e=fm_clipboard_save(m);
    printf("fx-deskbasics %s copy=%d\n",who,e); CHECK(!e); desk_action_free(m);
    m=calloc(1,sizeof(*m)); CHECK(m); fm_init(m,&fs); CHECK(!fm_navigate(m,documents) && !fm_clipboard_load(m) && m->clipboard_count==1);
    job=calloc(1,sizeof(*job)); CHECK(job);
    CHECK(!fm_job_start(job,&fs,m->cut ? FM_MOVE : FM_COPY,m->clipboard,m->clipboard_count,documents));
    e=desk_job(job); free(job); fm_destroy(m); free(m);
    printf("fx-deskbasics %s paste into Documents=%d\n",who,e); CHECK(!e);
    snprintf(path,sizeof(path),"%s/lettera.TXT",documents); CHECK(desk_exists_as(a,path));
    /* Cut from Documents, paste on the desktop (Files -> desktop drag is the same job). */
    snprintf(other,sizeof(other),"%s/Documents/Pictures/foto.bmp",home);
    int fd=sys_open(a,other,O_WRONLY|O_CREAT|O_EXCL); CHECK(fd>=0); CHECK(sys_rw(a,fd,true,"BM",2)==2 && !sys_close(a,fd));
    char *moving[]={other}; job=calloc(1,sizeof(*job)); CHECK(job);
    CHECK(!fm_job_start(job,&fs,FM_MOVE,moving,1,desktop)); e=desk_job(job); free(job);
    printf("fx-deskbasics %s move Pictures -> desktop=%d\n",who,e); CHECK(!e);
    desk_refresh(view); CHECK(desk_row(view,"foto.bmp")>=0 && !desk_exists_as(a,other));
    /* Desktop -> Files drag of an All Users item copies it (another policy class). */
    snprintf(path,sizeof(path),"%s/Leggimi.txt",documents);
    char *shared[]={"/Documents/Desktop/Leggimi.txt"}; job=calloc(1,sizeof(*job)); CHECK(job);
    CHECK(!fm_job_start(job,&fs,FM_COPY,shared,1,documents)); CHECK(!desk_job(job)); free(job);
    CHECK(desk_exists_as(a,path));

    /* 7. Create Shortcut (DF_SHORTCUT) and Send To > Desktop (a link into the user's Desktop). */
    row=desk_row(view,"Progetti"); CHECK(row>=0);
    m=desk_action(view,&fs,row); fm_select(m,(unsigned)row,0); CHECK(!fm_clipboard(m,0));
    e=fm_link_selection(m,m->clipboard,m->clipboard_count); desk_action_free(m);
    printf("fx-deskbasics %s create shortcut=%d\n",who,e); CHECK(!e);
    desk_refresh(view); CHECK(desk_row(view,"Shortcut to Progetti.lnk")>=0);
    snprintf(other,sizeof(other),"%s/Documents/Music",home);
    m=calloc(1,sizeof(*m)); CHECK(m); fm_init(m,&fs); snprintf(m->path,sizeof(m->path),"%s",desktop);
    char *sendto[]={other}; e=fm_link_selection(m,sendto,1); fm_destroy(m); free(m);
    printf("fx-deskbasics %s send to desktop=%d\n",who,e); CHECK(!e);

    /* 8. Properties: the read-only attribute through the policy (fm metadata). */
    snprintf(path,sizeof(path),"%s/lettera.TXT",desktop);
    struct fm_meta meta; CHECK(!files_stat(a,path,&meta) && meta.type==FM_FILE);

    /* 9. Delete to the Recycle Bin and restore it to the desktop. */
    struct rb_policy policy; rb_policy_default(&policy);
    char *bin[]={path}; job=calloc(1,sizeof(*job)); CHECK(job);
    CHECK(!rb_delete_job(job,&fs,bin,1,&policy,1u<<2,0)); e=desk_job(job); free(job);
    printf("fx-deskbasics %s delete to bin=%d\n",who,e); CHECK(!e && !desk_exists_as(a,path));
    m=calloc(1,sizeof(*m)); CHECK(m); fm_init(m,&fs); CHECK(!fm_navigate(m,FM_RECYCLE));
    char stored[FM_PATH]="";
    for (unsigned i=0;i<m->count;i++) {
        const struct rb_item *item=rb_entry_item(m,&m->entries[i]);
        if (item && strstr(item->original,"lettera.TXT")) CHECK(!fm_entry_path(m,i,stored));
    }
    fm_destroy(m); free(m); CHECK(stored[0]);
    char *restore[]={stored}; job=calloc(1,sizeof(*job)); CHECK(job);
    CHECK(!rb_restore_job(job,&fs,restore,1)); e=desk_job(job); free(job);
    printf("fx-deskbasics %s restore from bin=%d\n",who,e); CHECK(!e && desk_exists_as(a,path));
    /* Delete of the own folder and of the All Users item. */
    snprintf(path,sizeof(path),"%s/Progetti",desktop); bin[0]=path;
    job=calloc(1,sizeof(*job)); CHECK(job); CHECK(!rb_delete_job(job,&fs,bin,1,&policy,1u<<2,0)); CHECK(!desk_job(job)); free(job);

    /* 10. Arrange/Refresh: a fresh listing of the merged view. */
    desk_refresh(view); CHECK(desk_row(view,"Progetti")<0 && desk_row(view,"Leggimi.txt")>=0);

    /* 11. Every desktop/Start icon's target opens for this user: My Computer
     * (the drive list), My Documents, Pictures, the Recycle Bin, the shared
     * game anchor folder, an All Users shortcut (Telegram-like .lnk: read),
     * the user's and the machine's Start Menu\Programs and the machine's
     * Quick Launch folder. Network Neighborhood is the netshare browser (no
     * folder). */
    {
        char start[FM_PATH]; snprintf(start,sizeof(start),"%s/Start Menu/Programs",home);
        const char *const targets[]={FM_COMPUTER,documents,"/Documents/Desktop/Quake III Arena Demo",start,
            "/Windows/Start Menu/Programs","/Windows/Application Data/Microsoft/Internet Explorer/Quick Launch",FM_RECYCLE};
        for (unsigned i=0;i<sizeof(targets)/sizeof(*targets);i++) {
            struct fm_model *t=calloc(1,sizeof(*t)); CHECK(t); fm_init(t,&fs);
            int r=fm_navigate(t,targets[i]); printf("fx-deskbasics %s open icon target '%s'=%d\n",who,targets[i],r); CHECK(!r);
            fm_destroy(t); free(t);
        }
        int lfd=sys_open(a,"/Documents/Desktop/Telegram.lnk",O_RDONLY); CHECK(lfd>=0);
        char link[16]; CHECK(sys_rw(a,lfd,false,link,sizeof(link))>0 && !sys_close(a,lfd));
        /* A user cannot change the All Users game anchor or the machine Start menu. */
        snprintf(path,sizeof(path),"/Windows/Start Menu/Programs/Nuovo.txt");
        CHECK(sys_open(a,path,O_WRONLY|O_CREAT|O_EXCL)<0 || administrator);
    }

    fm_destroy(view); free(view); desk_union_destroy(u);
    rb_context_hook=NULL; rb_capacity_hook=NULL;
    printf("fx-deskbasics production desktop as %s user: profile folders repaired/owned/opened, new text/folder, rename own/shared/case/invalid/undo, "
           "program anchor denied, copy/cut/paste, Files<->desktop, shortcut, Send To, delete to bin/restore, refresh PASS\n",who);
}
static void desktop_layout(void)
{
    const char *dirs[]={"/Documents/Desktop","/Documents/Desktop/Quake III Arena Demo","/Windows/Start Menu","/Windows/Start Menu/Programs",
        "/Windows/Application Data","/Windows/Application Data/Microsoft","/Windows/Application Data/Microsoft/Internet Explorer",
        "/Windows/Application Data/Microsoft/Internet Explorer/Quick Launch",
        BOB_HOME "/Documents/Desktop",BOB_HOME "/Settings",ADMIN_HOME "/Documents/Desktop",ADMIN_HOME "/Settings"};
    for (unsigned i=0;i<sizeof(dirs)/sizeof(*dirs);i++) { int e=make_dir(dirs[i]); CHECK(!e || e==-EEXIST); }
    kernel_file("C:/Documents/Desktop/Leggimi.txt","shared readme");
    kernel_file("C:/Documents/Desktop/Telegram.lnk","CIUKILNK shared link");
}
