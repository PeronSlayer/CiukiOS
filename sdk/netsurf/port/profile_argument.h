/* Native and host private-profile argument. SPDX-License-Identifier: MIT */
#ifndef CIUKI_NETSURF_PROFILE_ARGUMENT_H
#define CIUKI_NETSURF_PROFILE_ARGUMENT_H
#include <string.h>
static inline int ciuki_profile_argument(const char *arg,const char **root)
{
    if (strncmp(arg,"--ciuki-profile=",16)) return 0;
    if (arg[16]!='/') return -1;
    *root=arg+16;return 1;
}
#endif
