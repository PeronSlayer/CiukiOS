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
#endif
