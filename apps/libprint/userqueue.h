/* The folder of a profile session's own spool queue and per-user printer connections: <profile>/Settings/Spool, for a
 * valid profile root only (sec-user-05; fx-layout L5 accepts the committed root of either layout). Shared by the native
 * queue (print.c) and readers that open the files through their own file layer (the Files printers folder).
 * fx-pointprint continuation 19. SPDX-License-Identifier: MIT */
#ifndef CIUKI_LIBPRINT_USERQUEUE_H
#define CIUKI_LIBPRINT_USERQUEUE_H
#include <stdio.h>
#include <string.h>
#include "../../src/shared/native_locations.h"
#ifndef CP_PROFILES                 /* host tests point the profiles at a scratch folder */
#define CP_PROFILES "/Windows/Profiles/"
#endif
/* 1 and the folder in out, or 0 (no valid profile: the machine queue stays). */
static inline int cp_user_queue(const char *profile, char *out, size_t cap)
{
    const size_t prefix = sizeof(CP_PROFILES) - 1;
    if (!profile || ((strncmp(profile, CP_PROFILES, prefix) || !profile[prefix]) && !nl_location_native_path(profile)) ||
        strlen(profile) >= 96 || strstr(profile, "/.."))
        return 0;
    int n = snprintf(out, cap, "%s/Settings/Spool", profile);
    return n > 0 && (size_t)n < cap;
}
#endif
