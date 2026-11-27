/* SPDX-License-Identifier: MIT
 * fx-deskbasics: the standard folder set of every user profile, below the
 * committed root /Windows/Profiles/<uid> (C:\Windows\Profiles\<name> in
 * Windows 98 with user profiles enabled; the per-user shell folders of the
 * Windows 98 Resource Kit's MSBATCH.INF sample, [User.Box.One]/[User.Box.Two]:
 * Desktop, NetHood, Recent, Start Menu, Programs, Startup, each with a
 * DefaultDir that Windows creates when it is missing; CiukiOS has no
 * NetHood folder, Network Neighborhood is the netshare browser). My Documents and its
 * My Pictures/My Music/My Videos children follow the Windows Me/XP layout
 * (CSIDL_PERSONAL, CSIDL_MYPICTURES, CSIDL_MYMUSIC, CSIDL_MYVIDEO); CiukiOS
 * keeps the English base names and shows the localized display names.
 *
 * The logon repair of the session desktop (apps/desktop/logon_session.c)
 * and Files' recreate question (apps/files/app.c) use this list; it recreates
 * any folder a profile made by an older release lacks, or the user removed,
 * with the user's own subject (so the user owns it). The ACCOUNT service's
 * fresh-profile skeleton (apps/accounts/owner_kernel.c, plus Settings) and
 * the G32 profile preparation (apps/desktop/users_io.c) carry the same set.
 * Parents precede children.
 * A location list only, never an authority: the kernel checks every access. */
#ifndef CIUKI_PROFILE_FOLDERS_H
#define CIUKI_PROFILE_FOLDERS_H
#include <errno.h>
#include <stdio.h>
#include <string.h>
static const char *const profile_shell_folders[]={
    "Documents", "Documents/Desktop", "Documents/Pictures", "Documents/Music", "Documents/Videos", /* l10n-ignore */
    "Favorites", "Application Data", "Recent", "SendTo", "Templates",                             /* l10n-ignore */
    "Start Menu", "Start Menu/Programs", "Start Menu/Programs/StartUp"                             /* l10n-ignore */
};
#define PROFILE_SHELL_FOLDER_COUNT (sizeof(profile_shell_folders)/sizeof(*profile_shell_folders))
/* The leaves the desktop and Start menu open directly (My Documents and the
 * media folders): a missing one is recreated on demand before Files opens it. */
static inline int profile_media_folder(const char *leaf)
{
    return !strcmp(leaf,"Documents") || !strcmp(leaf,"Documents/Pictures") || !strcmp(leaf,"Documents/Music") || /* l10n-ignore */
           !strcmp(leaf,"Documents/Videos") || !strcmp(leaf,"Documents/Desktop");                              /* l10n-ignore */
}
/* kind: 1 a directory, 0 missing, negative errno (ENOTDIR for a file in the way). */
struct profile_folder_io {
    void *ctx;
    int (*kind)(void *ctx, const char *path);
    int (*mkdir)(void *ctx, const char *path);
};
/* fx-layout (img53L): the native profile root /CiukiOS/Users/<name>
 * (docs/validation/fx-layout.md) carries the same set at its native
 * locations: Desktop, Pictures, Music and Videos are the profile's own
 * folders and Application Data is AppData/Roaming (native_locations.h,
 * contract folder IDs 5, 8-10, 16). Parents precede children. */
static const char *const profile_native_shell_folders[]={
    "Documents", "Desktop", "Pictures", "Music", "Videos", "Downloads",                            /* l10n-ignore */
    "Favorites", "AppData", "AppData/Roaming", "Recent", "SendTo", "Templates",                    /* l10n-ignore */
    "Start Menu", "Start Menu/Programs", "Start Menu/Programs/StartUp"                             /* l10n-ignore */
};
#define PROFILE_NATIVE_SHELL_FOLDER_COUNT (sizeof(profile_native_shell_folders)/sizeof(*profile_native_shell_folders))
/* 1 a layout-0 root, 2 a native root, 0 neither. */
static inline int profile_root_kind(const char *root)
{
    static const char prefix[]="/Windows/Profiles/", native[]="/CiukiOS/Users/";
    size_t n=root ? strlen(root) : 0;
    if (!n || n>=200 || strstr(root,"/..")) return 0;
    if (n>sizeof(prefix)-1 && !strncmp(root,prefix,sizeof(prefix)-1) && !strchr(root+sizeof(prefix)-1,'/')) return 1;
    if (n>sizeof(native)-1 && !strncmp(root,native,sizeof(native)-1) && !strchr(root+sizeof(native)-1,'/')) return 2;
    return 0;
}
static inline int profile_root_valid(const char *root) { return profile_root_kind(root)!=0; }
/* The folder set of ROOT's layout (NULL for an invalid root). */
static inline const char *const *profile_shell_folder_set(const char *root,unsigned *count)
{
    int kind=profile_root_kind(root);
    *count=kind==2 ? (unsigned)PROFILE_NATIVE_SHELL_FOLDER_COUNT : kind==1 ? (unsigned)PROFILE_SHELL_FOLDER_COUNT : 0;
    return kind==2 ? profile_native_shell_folders : kind==1 ? profile_shell_folders : NULL;
}
/* Creates every missing folder of the set below root. Returns the number
 * created (0: nothing was missing) or the first negative errno; a failure
 * stops nothing else than the folders below the failed one. */
static inline int profile_folders_repair_io(const struct profile_folder_io *io, const char *root)
{
    unsigned count=0; const char *const *set=profile_shell_folder_set(root,&count);
    if (!io || !io->kind || !io->mkdir || !set) return -EINVAL;
    int made=0, first=0;
    for (unsigned i=0;i<count;i++) {
        char path[256]; int n=snprintf(path,sizeof(path),"%s/%s",root,set[i]);
        if (n<0 || (size_t)n>=sizeof(path)) { if (!first) first=-ENAMETOOLONG; continue; }
        int k=io->kind(io->ctx,path);
        if (k==1) continue;
        int e=k<0 ? k : io->mkdir(io->ctx,path);
        if (e==-EEXIST && io->kind(io->ctx,path)==1) e=0;
        if (e) { if (!first) first=e; continue; }
        made++;
    }
    return first ? first : made;
}
#endif
