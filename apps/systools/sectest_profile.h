/* Location validation for the native security probe, never authorization.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_SECTEST_PROFILE_H
#define CIUKI_SECTEST_PROFILE_H
#include "../../src/shared/native_locations.h"
#include <string.h>
#include <strings.h>
static inline const char *st_profile_parent(const char *root)
{
    if (nl_location_native_path(root)) return "/CiukiOS/Users";
    if (!root || strncmp(root,"/Windows/Profiles/",18) || strlen(root)!=27 ||
        (root[18]!='u' && root[18]!='U')) return NULL;
    for (unsigned i=19;i<27;i++)
        if (!((root[i]>='0' && root[i]<='9') || (root[i]>='a' && root[i]<='f') ||
              (root[i]>='A' && root[i]<='F'))) return NULL;
    return "/Windows/Profiles";
}
static inline int st_profile_inside(const char *path,const char *root)
{
    if (!path || !root) return 0;
    size_t n=strlen(root);
    if (strncasecmp(path,root,n) || path[n]!='/') return 0;
    for (const char *p=path+n;*p;) {
        if (*p++!='/') continue;
        size_t k=strcspn(p,"/");
        if (!k || (k==1 && p[0]=='.') || (k==2 && p[0]=='.' && p[1]=='.')) return 0;
        p+=k;
    }
    return 1;
}
#endif
