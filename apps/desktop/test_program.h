/* SPDX-License-Identifier: MIT
 * Installed suite helpers: launchable by name, never application shortcuts. */
#ifndef CIUKI_DESKTOP_TEST_PROGRAM_H
#define CIUKI_DESKTOP_TEST_PROGRAM_H
#include <string.h>
#include <strings.h>
static inline const char *desk_test_program_path(const char *name)
{
    if (!strcasecmp(name,"gfxdemo")) return "/System/tests/gfxdemo";
    if (!strcasecmp(name,"demo")) return "/System/tests/demo";
    if (!strcasecmp(name,"libc_smoke")) return "/System/tests/libc_smoke";
    if (!strcasecmp(name,"sectest")) return "/System/tests/sectest";
    return NULL;
}
static inline const char *desk_test_program_name(const char *path)
{
    const char *base=strrchr(path,'/');
    const char *target=base ? desk_test_program_path(base+1) : NULL;
    return target && !strcasecmp(path,target) ? strrchr(target,'/')+1 : NULL;
}
#endif
