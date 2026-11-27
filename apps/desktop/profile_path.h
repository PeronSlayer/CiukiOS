/* SPDX-License-Identifier: MIT
 * fx-layout L5: the shape of a stored profile path of either layout. Pure
 * string code with no <sys/stat.h>: the SDK's header defines stat as a
 * macro, and personal_dir.h is included by programs with members of that
 * name (WordPad's file interface). */
#ifndef CIUKI_PROFILE_PATH_H
#define CIUKI_PROFILE_PATH_H
#include <stddef.h>
#include <string.h>
#include <strings.h>
/* The part of PATH after "<profiles directory>/<name>" for a profile path
 * of either layout ("/Windows/Profiles/<name>", "/CiukiOS/Users/<name>",
 * compared without case): a pointer to the following '/' or the terminator,
 * NULL when PATH is not below a profiles directory or the name is "." or
 * "..". A shape check for stored paths; the kernel decides access. */
static inline const char *profile_path_tail(const char *path)
{
    static const char *const bases[]={"/Windows/Profiles/","/CiukiOS/Users/"};
    for(unsigned i=0;path && i<2;i++) {
        size_t n=strlen(bases[i]);
        if(strncasecmp(path,bases[i],n)) continue;
        const char *name=path+n,*end=name+strcspn(name,"/");
        if(end==name || (end-name==1 && name[0]=='.') || (end-name==2 && name[0]=='.' && name[1]=='.')) return NULL;
        return end;
    }
    return NULL;
}
#endif
