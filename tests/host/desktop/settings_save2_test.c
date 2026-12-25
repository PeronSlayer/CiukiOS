/* SPDX-License-Identifier: MIT
 * fx-settings-save-2: a standard user's session keeps its per-user program
 * state (Folder Options, the Files Undo journal, the drag data object, the
 * shell selection hand-off, Scheduled Tasks, CiukPaint/CiukNote/Minesweeper
 * options) in its personal directory while the machine settings folder is
 * read-only, adopts the machine copy an earlier release wrote on the first
 * read, and reads its own values back after logoff/logon; another user starts
 * from the machine copy. Compiled with DESK_MACHINE_SETTINGS_DIR and SS_PATH
 * redirected into the scratch tree (the harness makes that folder 0555).
 * Usage: settings_save2_test <phase> <work>; phases: machine, first, again, other. */
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "../../../apps/files/model.h"
#include "../../../apps/files/operations.h"
#include "../../../apps/desktop/personal_dir.h"
#include "../../../apps/desktop/personal_adopt.h"
#include "../../../apps/systools/schedule_path.h"

static int v_stat(void *c, const char *p, struct fm_meta *m)
{
    (void)c; struct stat s; if (stat(p,&s)) return -errno;
    memset(m,0,sizeof(*m)); m->type=S_ISDIR(s.st_mode)?FM_DIR:S_ISREG(s.st_mode)?FM_FILE:FM_OTHER; m->size=(uint64_t)s.st_size; return 0;
}
static int v_mkdir(void *c, const char *p) { (void)c; return mkdir(p,0700) ? -errno : 0; }
static int v_rename(void *c, const char *a, const char *b) { (void)c; return rename(a,b) ? -errno : 0; }
static int v_unlink(void *c, const char *p) { (void)c; return unlink(p) ? -errno : 0; }
static int v_open(void *c, const char *p, int create)
{ (void)c; int fd=open(p,create ? O_WRONLY|O_CREAT|O_EXCL : O_RDONLY,0600); return fd<0 ? -errno : fd; }
static int v_read(void *c, int fd, void *b, unsigned n) { (void)c; ssize_t r=read(fd,b,n); return r<0 ? -errno : (int)r; }
static int v_write(void *c, int fd, const void *b, unsigned n) { (void)c; ssize_t r=write(fd,b,n); return r<0 ? -errno : (int)r; }
static int v_sync(void *c, int fd) { (void)c; return fsync(fd) ? -errno : 0; }
static int v_close(void *c, int fd) { (void)c; return close(fd) ? -errno : 0; }
static const struct fm_vfs posix={NULL,NULL,v_stat,v_mkdir,v_rename,v_unlink,NULL,v_open,v_read,v_write,v_sync,v_close,NULL,NULL,NULL,NULL,NULL, .link_target = NULL};

static char work[512];
static int text_is(const char *path, const char *want)
{
    char got[512]={0}; FILE *f=fopen(path,"rb"); if (!f) return 0;
    size_t n=fread(got,1,sizeof(got)-1,f); fclose(f); got[n]=0; return !strcmp(got,want);
}
static void write_text(const char *path, const char *text)
{ FILE *f=fopen(path,"wb"); assert(f && fputs(text,f)>=0 && !fclose(f)); }
static int under(const char *path, const char *dir) { size_t n=strlen(dir); return !strncmp(path,dir,n) && path[n]=='/'; }

/* The pure rules, independent of the scratch tree. */
static void shape_rules(void)
{
    assert(desk_session_handoff(DESK_MACHINE_SETTINGS_DIR "/selection-17.dat","selection-"));
    assert(desk_session_handoff("/Windows/Profiles/CiukiUser/Settings/selection-3.dat","selection-"));
    assert(desk_session_handoff("/WINDOWS/PROFILES/Ciuki User/SETTINGS/open-12-1.lnk","open-"));
    assert(!desk_session_handoff("/Windows/Profiles/../Settings/selection-3.dat","selection-"));
    assert(!desk_session_handoff("/Windows/Profiles/CiukiUser/Documents/selection-3.dat","selection-"));
    assert(!desk_session_handoff("/Windows/Profiles/a/Settings/x/selection-3.dat","selection-"));
    assert(!desk_session_handoff("/Windows/Profiles/a/Settings/selection-","selection-"));
    assert(!desk_session_handoff("/Documents/selection-3.dat","selection-"));
    assert(!desk_session_handoff(DESK_MACHINE_SETTINGS_DIR "/open-1.lnk","selection-"));
}

int main(int argc, char **argv)
{
    assert(argc==3 && strlen(argv[2])<sizeof(work)-64);
    strcpy(work,argv[2]);
    const char *phase=argv[1];
    char machine[600], own[600], path[FM_PATH];
    snprintf(machine,sizeof(machine),"%s/system/settings",work);
    assert(!strcmp(machine,DESK_MACHINE_SETTINGS_DIR));
    shape_rules();
    struct fm_model *m=calloc(1,sizeof(*m)); assert(m); m->fs=posix;
    int attributes=0;

    if (!strcmp(phase,"machine")) {
        /* A profile-less process keeps the machine folder (the bootstrap
         * desktop); a standard user writing it is refused there. This is
         * where every program wrote before the change. */
        assert(!desk_personal_settings());
        assert(!strcmp(fm_session_file(FM_SESSION_DIR),machine));
        assert(!fm_view_load(m,&attributes) && m->show_hidden==1 && m->hide_extensions==0 && attributes==1);
        int e=fm_view_save(m,0); assert(e==-EACCES || e==-EPERM || e==-EROFS);
        assert(!desk_session_legacy(path,sizeof(path),"files.view"));
        assert(!strcmp(ss_session_path(path,sizeof(path)),SS_PATH));
        puts("settings-save-2 machine: profile-less paths unchanged, machine folder read-only");
        return 0;
    }
    const char *settings=getenv("CIUKI_SETTINGS"); assert(settings);
    assert(desk_personal_directory(own,sizeof(own)) && under(settings,own));
    int first=!strcmp(phase,"first"), again=!strcmp(phase,"again"), other=!strcmp(phase,"other");
    assert(first || again || other);

    /* Every per-user state file resolves into the personal directory. */
    assert(!strcmp(fm_session_file(FM_SESSION_DIR),own));
    for (unsigned i=FM_SESSION_UNDO;i<FM_SESSION_FILES;i++) assert(under(fm_session_file(i),own));
    assert(under(FM_UNDO_FILE,own) && under(FM_UNDO_LOCK_FILE,own));
    assert(under(ss_session_path(path,sizeof(path)),own));

    /* Folder Options: first read adopts the machine copy, later reads the user's. */
    assert(!fm_view_load(m,&attributes));
    snprintf(path,sizeof(path),"%s/files.view",own);
    if (first || other) {
        assert(m->show_hidden==1 && m->hide_system==0 && m->hide_extensions==0 && attributes==1);
        struct stat st; assert(!stat(path,&st));   /* adopted into the profile */
    }
    if (first) { m->show_hidden=0; m->hide_extensions=1; assert(!fm_view_save(m,0)); }
    if (again) assert(m->show_hidden==0 && m->hide_extensions==1 && attributes==0);

    /* Recycle Bin Properties belong to this uid's Settings directory and
     * survive a fresh process; another user starts from safe defaults. */
    assert(under(RB_POLICY_FILE,own));
    struct rb_policy recycle;assert(!rb_policy_load(&posix,&recycle));
    if(first || other) assert(recycle.percent==10 && !recycle.independent && !recycle.nuke);
    if(first) {
        recycle.percent=17;recycle.independent=1;recycle.drive_percent[3]=23;
        assert(!rb_policy_save(&posix,&recycle));
    }
    if(again) assert(recycle.percent==17 && recycle.independent && recycle.drive_percent[3]==23);

    /* Drag data object and selection hand-off: written in the profile. */
    char *items[]={"/Documents/a.txt","/Documents/b"};
    assert(!fm_drag_save(&posix,items,"FD",2));
    char **back=NULL,*types=NULL; unsigned count=0;
    assert(!fm_drag_load(&posix,&back,&types,&count) && count==2 && !strcmp(back[1],"/Documents/b") && types[1]=='D');
    fm_drag_free(back,types,count);
    char selection[FM_PATH];
    assert(!fm_shell_selection_write(&posix,items,2,selection) && under(selection,own));
    assert(!strncmp(strrchr(selection,'/')+1,"selection-",10));
    assert(!fm_shell_selection_read(&posix,selection,&back,&count) && count==2);
    fm_drag_free(back,NULL,count); assert(!unlink(selection));

    /* Scheduled Tasks: the machine list is adopted, the user's edits kept. */
    ss_session_path(path,sizeof(path));
    if (first || other) assert(text_is(path,"task=machine\n"));
    if (first) write_text(path,"task=machine\ntask=mine\n");
    if (again) assert(text_is(path,"task=machine\ntask=mine\n"));

    /* Application options adopted from HOME or the machine folder. */
    char home[600], paint[600]; const char *h=getenv("HOME"); assert(h);
    snprintf(home,sizeof(home),"%s/ciukpaint.cfg",h);
    assert(desk_personal_path(paint,sizeof(paint),"ciukpaint.cfg"));
    if (first) assert(desk_personal_adopt(paint,home)==0 && text_is(paint,"palette=home\n"));
    if (other) {
        char legacy[600]; assert(desk_personal_adopt(paint,home)==-ENOENT);
        assert(desk_session_legacy(legacy,sizeof(legacy),"ciukpaint.cfg") && !desk_personal_adopt(paint,legacy) && text_is(paint,"palette=machine\n"));
    }
    if (again) { write_text(home,"palette=changed-at-home\n"); assert(!desk_personal_adopt(paint,home) && text_is(paint,"palette=home\n")); }
    printf("settings-save-2 %s: per-user state in the profile, machine folder untouched\n",phase);
    free(m); return 0;
}
