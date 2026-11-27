/* img53L: NetSurf's per-user trust store accepts the committed profile root
 * of either layout. Layout 1 (/CiukiOS/Users/<login>) was refused with
 * EACCES, so a native session had no trusted roots of its own.
 * SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "trust_store.h"
static int path_for(const char *profile,char out[256])
{
    unsetenv("CIUKI_HOST_TRUST_DIR");
    if(profile) setenv("USERPROFILE",profile,1); else unsetenv("USERPROFILE");
    return ciuki_trust_path(out,0);
}
int main(void)
{
    char out[256];
    assert(!path_for("/Windows/Profiles/u000003e8",out) && !strcmp(out,"/Windows/Profiles/u000003e8/Settings/Security/Trusted Roots"));
    assert(!path_for("/CiukiOS/Users/CiukiUser",out) && !strcmp(out,"/CiukiOS/Users/CiukiUser/Settings/Security/Trusted Roots"));
    assert(!path_for("/CiukiOS/Users/CiukiAdministrator",out));
    assert(!path_for("/CiukiOS/Users/Guest",out));
    assert(path_for(NULL,out)==-EACCES && path_for("/CiukiOS/Users",out)==-EACCES);
    assert(path_for("/CiukiOS/Users/../System",out)==-EACCES && path_for("/CiukiOS/System",out)==-EACCES);
    assert(path_for("/CiukiOS/Users/CiukiUser/Settings",out)==-EACCES);
    puts("PASS netsurf trust store: profile root of both layouts");
    return 0;
}
