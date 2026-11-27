/* SPDX-License-Identifier: MIT -- seed only the current profile's links. */
#ifndef CIUKI_DISK_TOOLS_IO_H
#define CIUKI_DISK_TOOLS_IO_H
#include "customize_io.h"
#include "l10n.h"   /* fx-l10n: D_() for the disk tool labels */
#include "../files/disk_tools.h"
static inline int sh_disk_tools_seed(const char *programs)
{
    char marker[CFG_PATH_MAX],folder[CFG_PATH_MAX];
    int e=sh_join(marker,sizeof(marker),programs,".fx-bc-disk-tools");
    if (!e) e=sh_join(folder,sizeof(folder),programs,"Accessories/System Tools"); /* l10n-ignore */
    if (e) return e;
    struct stat st;
    if (!stat(marker,&st)) return 0;
    if (errno!=ENOENT) return -errno;
    for (unsigned k=0;k<FM_DISK_TOOL_COUNT;k++) {
        /* fx-iconaudit: the English name, shown translated by the Start menu (shell.c seeded_label), as the other seeded shortcuts. */
        e=sh_shortcut_add(folder,"/Programs/files",fm_disk_tools[k].label,fm_disk_tools[k].argument);
        if (e && e!=-EEXIST) return e;
    }
    return sh_write_atomic(marker,"1\n",2);
}
#endif
