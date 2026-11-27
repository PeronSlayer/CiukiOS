/* SPDX-License-Identifier: MIT
 * fx-iconaudit: the default All Users Start Menu\Programs layout (Windows 98:
 * Accessories > Communications, Entertainment, System Tools; Developer for
 * developer and demo programs) and the one-time move of a profile seeded with
 * the G20 layout. Used by the shortcut worker (customize_runtime.inc) and the
 * host frame test (tests/host/desktop/iconaudit_menu_test.c). Internal. */
#ifndef CIUKI_START_LAYOUT_H
#define CIUKI_START_LAYOUT_H
#include "customize_io.h"
#include "catalog.h"
#include "desktop.h"
#include "shell.h"
#include <sys/stat.h>
#include <unistd.h>
/* fx-iconaudit: where the G20 seed (before the Windows 98 layout) put a
 * program's shortcut: by its built-in category; Sound Recorder and Network
 * Neighborhood and Sharing had no programs[] row and went to Developer. */
static inline const char *sh_layout_old_group(const char *name)
{
    if (!strcmp(name,"recorder") || !strcmp(name,"netshare")) return "Developer"; /* l10n-ignore: folder path */
    const char *category=desk_program_category(name);
    if (!strcmp(category,"hidden")) return NULL;
    return !strcmp(category,"accessories") ? "Accessories" : !strcmp(category,"system-tools") ? "Accessories/System Tools" : /* l10n-ignore */
           !strcmp(category,"developer") ? "Developer" : !strcmp(category,"games") ? "Games/Classic Games" : ""; /* l10n-ignore */
}
static inline int sh_layout_path(char *out,const char *programs,const char *group,const char *label)
{
    char folder[CFG_PATH_MAX],name[72];
    snprintf(name,sizeof(name),"%s.lnk",label);
    return sh_join(folder,sizeof(folder),programs,group) || sh_join(out,CFG_PATH_MAX,folder,name) ? -ENAMETOOLONG : 0;
}
static inline int sh_layout_add(const char *programs,const char *group,const char *target,const char *label,const char *args)
{
    char folder[CFG_PATH_MAX];
    if (sh_join(folder,sizeof(folder),programs,group)) return -ENAMETOOLONG;
    int r=sh_shortcut_add(folder,target,label,args);
    return r==-EEXIST ? 0 : r;
}
/* fx-iconaudit: a profile seeded with the old layout gets the Windows 98 one
 * once. Only the shortcuts the seed itself wrote move, by their seeded name
 * and folder; a name already taken at the destination stays where it is,
 * and a seeded shortcut of a program that no longer has one (Control Panel,
 * Printers, Task Manager, CiukiOS Help: Settings and Start) is removed only
 * when it still points at that program. User shortcuts are never touched. */
static inline int sh_layout_migrate(const char *programs,const struct desk_program *list,unsigned count)
{
    char from[CFG_PATH_MAX],to[CFG_PATH_MAX];struct stat st;
    struct desk_launch_record *r=calloc(1,sizeof(*r));
    if (!r) return -ENOMEM;
    int error=0;
    for (unsigned k=0;k<count+1 && !error;k++) {
        const char *name=k<count ? list[k].name : "cdplayer";
        const char *old=k<count ? sh_layout_old_group(name) : "Accessories", *group=desk_program_start_group(name); /* l10n-ignore */
        if (!old || (group && !strcmp(old,group))) continue;
        if (sh_layout_path(from,programs,old,desk_program_menu_label(name)) || stat(from,&st)) continue;
        if (!group) {
            memset(r,0,sizeof(*r));
            if (k<count && !sh_shortcut_read(from,r) && !strcmp(r->target,list[k].path) && unlink(from)) error=-errno;
            continue;
        }
        if (sh_layout_path(to,programs,group,desk_program_menu_label(name)) || !stat(to,&st)) continue;
        char folder[CFG_PATH_MAX];
        if (sh_join(folder,sizeof(folder),programs,group) || (error=sh_mkdirs(folder))) break;
        if (rename(from,to)) error=-errno;
    }
    free(r);
    /* Programs added to the layout since the first seed (Phone Dialer). */
    for (unsigned k=0;k<desk_program_win32_count() && !error;k++) {
        const char *label,*group,*target=desk_program_win32(k,&label,&group);
        if (group && strcmp(target,"C:\\WINDOWS\\CDPLAYER.EXE")) error=sh_layout_add(programs,group,target,label,NULL);
    }
    return error;
}
/* fx-areafix1: the G20 seed named the shortcuts of Sound Recorder and Network
 * Neighborhood and Sharing after the program ("recorder", "netshare"): they had
 * no programs[] row, so desk_program_menu_label returned the name. The
 * fx-iconaudit move looks for the labels of today and left both in Developer,
 * where the trial Start menu showed "netshare" on the Network Neighborhood
 * picture (shell.menu census). Once per profile: such a shortcut that still
 * points at its program moves to its Windows 98 folder under its label, or is
 * removed when the program has no Start shortcut (netshare: desktop icon only). */
static inline int sh_layout_migrate_names(const char *programs,const struct desk_program *list,unsigned count)
{
    static const char *const renamed[]={"recorder","netshare"};
    char from[CFG_PATH_MAX],to[CFG_PATH_MAX],folder[CFG_PATH_MAX];struct stat st;
    struct desk_launch_record *r=calloc(1,sizeof(*r));
    if (!r) return -ENOMEM;
    int error=0;
    for (unsigned k=0;k<count && !error;k++) {
        int listed=0;
        for (unsigned n=0;n<sizeof(renamed)/sizeof(*renamed);n++) listed|=!strcmp(list[k].name,renamed[n]);
        if (!listed || sh_layout_path(from,programs,"Developer",list[k].name) || stat(from,&st)) continue; /* l10n-ignore: folder path */
        memset(r,0,sizeof(*r));
        if (sh_shortcut_read(from,r) || strcmp(r->target,list[k].path)) continue;   /* a user's own shortcut stays */
        const char *group=desk_program_start_group(list[k].name);
        if (!group) { if (unlink(from)) error=-errno; continue; }
        if (sh_layout_path(to,programs,group,desk_program_menu_label(list[k].name))) continue;
        if (!stat(to,&st)) { if (unlink(from)) error=-errno; continue; }   /* the Windows 98 shortcut exists: drop the old one */
        if (sh_join(folder,sizeof(folder),programs,group) || (error=sh_mkdirs(folder))) break;
        if (rename(from,to)) error=-errno;
    }
    free(r);
    return error;
}
/* fx-areafix2: a /Programs program the catalogue does not know is seeded as
 * Developer\<program name> (desk_program_start_group). A program that ships
 * its own Start menu shortcut (a private payload: "CiukiGram Messaging.lnk"
 * to /Programs/telegram) then showed twice, once under the binary's name, on
 * the same picture (trial upd12j shell.menu same_icon=CiukiGram Messaging=
 * telegram). The Windows 98 Start menu is the Start Menu folder's contents
 * (Resource Kit wrkc07_3.htm); the shell adds no entry of its own for a
 * program its installer already listed. */
static inline int sh_layout_named_after_binary(const char *name)
{
    const char *group=desk_program_start_group(name);
    return group && !strcmp(group,"Developer") && !strcmp(desk_program_menu_label(name),name); /* l10n-ignore: folder path */
}
/* Whether a shortcut under folder (other than skip, at most depth levels down)
 * starts target with no arguments. r is scratch space for one record. */
static inline int sh_layout_target_listed(const char *folder,const char *target,const char *skip,unsigned depth,struct desk_launch_record *r)
{
    DIR *dir=opendir(folder);
    if (!dir) return 0;
    int found=0; struct dirent *de; char path[CFG_PATH_MAX]; struct stat st;
    while (!found && (de=readdir(dir))) {
        if (de->d_name[0]=='.' || sh_join(path,sizeof(path),folder,de->d_name) || stat(path,&st)) continue;
        if (S_ISDIR(st.st_mode)) { if (depth) found=sh_layout_target_listed(path,target,skip,depth-1,r); continue; }
        size_t n=strlen(de->d_name);
        if (n<5 || strcasecmp(de->d_name+n-4,".lnk") || (skip && !strcmp(path,skip))) continue;
        memset(r,0,sizeof(*r));
        found=!sh_shortcut_read(path,r) && !strcmp(r->target,target) && !r->arguments[0];
    }
    closedir(dir);
    return found;
}
#define SH_LAYOUT_LISTED_DEPTH 4u
/* Once per profile: the Developer shortcut a seed named after such a program
 * goes when another shortcut in the Programs tree starts the same program;
 * a user's own shortcut (another target or arguments) stays. */
static inline int sh_layout_migrate_owned(const char *programs,const struct desk_program *list,unsigned count)
{
    char from[CFG_PATH_MAX];struct stat st;
    struct desk_launch_record *r=calloc(1,sizeof(*r));
    if (!r) return -ENOMEM;
    int error=0;
    for (unsigned k=0;k<count && !error;k++) {
        if (!sh_layout_named_after_binary(list[k].name) || sh_layout_path(from,programs,"Developer",list[k].name) || stat(from,&st)) continue; /* l10n-ignore: folder path */
        memset(r,0,sizeof(*r));
        if (sh_shortcut_read(from,r) || strcmp(r->target,list[k].path) || r->arguments[0]) continue;
        if (sh_layout_target_listed(programs,list[k].path,from,SH_LAYOUT_LISTED_DEPTH,r) && unlink(from)) error=-errno;
    }
    free(r);
    return error;
}
/* fx-iconaudit: the first seed of the All Users Programs folder in the Windows 98
 * layout (programs[] group; Windows 98 Resource Kit: Programs > Accessories >
 * Communications, Entertainment, System Tools), for the installed programs. */
static inline int sh_layout_seed(const char *programs,const struct desk_program *list,unsigned count)
{
    char group_path[CFG_PATH_MAX];
    int error=sh_mkdirs(programs);
    struct desk_launch_record *r=calloc(1,sizeof(*r));
    if (!error && !r) error=-ENOMEM;
    for (unsigned k=0;k<count && !error;k++) {
        const char *group=desk_program_start_group(list[k].name);
        if (!group) continue;   /* Settings, Start or Run only (U6-4: no default sectest shortcut) */
        /* fx-areafix2: a program that brought its own shortcut gets no Developer one named after its binary. */
        if (sh_layout_named_after_binary(list[k].name) && sh_layout_target_listed(programs,list[k].path,NULL,SH_LAYOUT_LISTED_DEPTH,r)) continue;
        error=sh_layout_add(programs,group,list[k].path,desk_program_menu_label(list[k].name),NULL);
    }
    free(r);
    /* The bundled Windows programs: CD Player (Entertainment), Phone Dialer (Communications). */
    for (unsigned k=0;k<desk_program_win32_count() && !error;k++) {
        const char *label,*group,*target=desk_program_win32(k,&label,&group);
        if (group) error=sh_layout_add(programs,group,target,label,NULL);
    }
    if (!error && sh_join(group_path,sizeof(group_path),programs,"Games")) error=-ENAMETOOLONG;
    if (!error) error=sh_mkdirs(group_path);
    for (unsigned k=0;k<DESK_GAME_COUNT && !error;k++) {
        char args[512];snprintf(args,sizeof(args),"\"--name=%s\" \"%s\"",desk_games[k].title,desk_games[k].command); /* l10n-ignore */
        int r=sh_shortcut_add(group_path,"/Programs/dosbox",desk_games[k].label,args);
        if (r && r!=-EEXIST) error=r;
    }
    if (!error && sh_join(group_path,sizeof(group_path),programs,"StartUp")) error=-ENAMETOOLONG;
    if (!error) error=sh_mkdirs(group_path);
    return error;
}
#endif
