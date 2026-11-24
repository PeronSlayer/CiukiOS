/* Process-local self-test queue; never redirects the installed spooler.
 * No privilege is conferred: ordinary filesystem access checks still apply.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_PRINT_AREATEST_ROOT_H
#define CIUKI_PRINT_AREATEST_ROOT_H
static inline int cp_areatest_root_valid(const char *p)
{
    static const char native[]="/Documents/SelfTest/AreaTest/Print";
    static const char windows[]="C:\\Documents\\SelfTest\\AreaTest\\Print";
    unsigned i=0;
    if(!p)return 0;
    while(p[i] && p[i]==native[i])i++;
    if(!p[i] && !native[i])return 1;
    i=0;while(p[i] && p[i]==windows[i])i++;
    return !p[i] && !windows[i];
}
#endif
