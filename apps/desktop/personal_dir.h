/* SPDX-License-Identifier: MIT
 * fx-settings-save: the session's per-user settings directory, the
 * HKEY_CURRENT_USER class of Windows 98/XP (Windows 98 Resource Kit,
 * chapter 31, Table 31.11: AppEvents, Control Panel, Software ... live in
 * the user's User.dat, "Whenever similar data exists in HKEY_LOCAL_MACHINE
 * and HKEY_CURRENT_USER, the data in HKEY_CURRENT_USER takes precedence").
 *
 * The directory holds the profile's desktop.cfg and its personal Desktop
 * registry root (<profile>/Settings, fx-endsave). Every process of a
 * session finds it the same way:
 *   1. CIUKI_PROFILE_SETTINGS, which the kernel generates for the processes
 *      LOGON launches (the session desktop, its window server);
 *   2. CIUKI_SETTINGS, which the desktop passes to every program it starts
 *      (Control Panel, NetSurf, accessories) as the same desktop.cfg, unless
 *      it names the machine file /system/settings/desktop.cfg (a profile-less
 *      bootstrap desktop: there is no current user).
 * A location only, never an authority: the kernel checks every access.
 * NULL when the process has no session profile (machine settings apply). */
#ifndef CIUKI_PERSONAL_DIR_H
#define CIUKI_PERSONAL_DIR_H
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "profile_path.h"
#include "../../sdk/private/machine_folders.h" /* fx-folderids */

static inline const char *desk_personal_settings(void)
{
    static const char *const names[]={"CIUKI_PROFILE_SETTINGS","CIUKI_SETTINGS"};
    for (unsigned i=0;i<2;i++) {
        const char *s=getenv(names[i]);
        if (!s || s[0]!='/' || strlen(s)>=200 || strstr(s,"/..") || !strrchr(s,'/')[1]) continue;
        /* The machine settings folder is never a user's (case-insensitive:
         * FAT spells /System and /system the same). */
        if (!strncasecmp(s,"/system/",8)) continue;
        return s;
    }
    return NULL;
}
/* The directory holding the session's desktop.cfg, or NULL. */
static inline const char *desk_personal_directory(char *out,size_t cap)
{
    const char *s=desk_personal_settings();
    if (!s) return NULL;
    size_t n=(size_t)(strrchr(s,'/')-s);
    if (!n || n>=cap) return NULL;
    memcpy(out,s,n); out[n]=0; return out;
}
/* <personal directory>/<leaf>, or NULL without a session profile. */
static inline const char *desk_personal_path(char *out,size_t cap,const char *leaf)
{
    char directory[256];
    if (!desk_personal_directory(directory,sizeof(directory))) return NULL;
    size_t a=strlen(directory),b=strlen(leaf);
    if (a+1+b>=cap) return NULL;
    memcpy(out,directory,a); out[a]='/'; memcpy(out+a+1,leaf,b+1);
    return out;
}
/* fx-settings-save-2: the folder of the session's per-user state files that
 * programs keep beside desktop.cfg (Folder Options, WordPad and CiukPaint
 * options, Scheduled Tasks, the Files undo journal, the drag data object and
 * the shell's hand-off files): the personal directory above, or the machine
 * folder of a profile-less process (bootstrap desktop, host tools), where
 * every program kept them before. */
#ifndef DESK_MACHINE_SETTINGS_DIR   /* host tests redirect the machine folder */
#define DESK_MACHINE_SETTINGS_DIR "/system/settings"
#endif
static inline const char *desk_session_directory(char *out,size_t cap)
{
    if (desk_personal_directory(out,cap)) return out;
    if (cap<sizeof(DESK_MACHINE_SETTINGS_DIR)) return NULL;
    memcpy(out,DESK_MACHINE_SETTINGS_DIR,sizeof(DESK_MACHINE_SETTINGS_DIR));
    return out;
}
/* <session directory>/<leaf>; NULL only when it does not fit. */
static inline const char *desk_session_path(char *out,size_t cap,const char *leaf)
{
    char directory[256];
    if (!desk_session_directory(directory,sizeof(directory))) return NULL;
    size_t a=strlen(directory),b=strlen(leaf);
    if (a+1+b>=cap) return NULL;
    memcpy(out,directory,a); out[a]='/'; memcpy(out+a+1,leaf,b+1);
    return out;
}
/* The machine-folder copy of a per-user file an earlier release wrote, the
 * source of the first-read migration; NULL when the session already uses
 * the machine folder (nothing to migrate). */
static inline const char *desk_session_legacy(char *out,size_t cap,const char *leaf)
{
    char own[256];
    if (!desk_personal_directory(own,sizeof(own))) return NULL;
    size_t a=sizeof(DESK_MACHINE_SETTINGS_DIR)-1,b=strlen(leaf);
    if (a+1+b>=cap) return NULL;
    memcpy(out,DESK_MACHINE_SETTINGS_DIR,a); out[a]='/'; memcpy(out+a+1,leaf,b+1);
    /* fx-folderids: a profile session; on a native one the machine folder
     * is spelled by its folder ID (SETTINGS 50), in place. */
    char spelled[256]; const char *native=ciuki_settings_path(out,spelled,sizeof(spelled));
    if (native!=out) { if (strlen(native)>=cap) return NULL; memcpy(out,native,strlen(native)+1); }
    return out;
}
/* A hand-off file another process of the session wrote: exactly
 * <dir>/<prefix><rest> with no further '/', where <dir> is the machine
 * folder or a profile's Settings folder (/Windows/Profiles/<name>/Settings),
 * compared without case (FAT). A shape check only: the kernel decides who
 * may read or remove it. */
static inline int desk_session_handoff(const char *path,const char *prefix)
{
    if (!path || !prefix) return 0;
    size_t at;
    if (!strncasecmp(path,DESK_MACHINE_SETTINGS_DIR "/",sizeof(DESK_MACHINE_SETTINGS_DIR))) at=sizeof(DESK_MACHINE_SETTINGS_DIR);
    else {
        /* fx-layout L5: a profile root of either layout (profile.h). */
        const char *slash=profile_path_tail(path);
        if (!slash || !*slash) return 0;
        if (strncasecmp(slash,"/Settings/",10)) return 0;
        at=(size_t)(slash-path)+10;
    }
    size_t p=strlen(prefix);
    return !strncasecmp(path+at,prefix,p) && path[at+p] && !strchr(path+at,'/');
}
#endif
