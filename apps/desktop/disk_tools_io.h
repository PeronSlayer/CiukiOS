/* SPDX-License-Identifier: MIT -- seed only the current profile's links. */
#ifndef CIUKI_DISK_TOOLS_IO_H
#define CIUKI_DISK_TOOLS_IO_H
#include "customize_io.h"
#include "l10n.h"   /* fx-l10n: D_() for the disk tool labels */
#include "../files/disk_tools.h"
/* The disk-tool links go once into PROGRAMS (the session's own Start Menu\Programs); RECORD, the
 * session's seed record (customize_io.h sh_seed_record_at, beside its desktop.cfg), says they did, so
 * a deleted link stays deleted. fx-gta3: the record was the dot file ".fx-bc-disk-tools" inside
 * PROGRAMS before; that file is migrated to RECORD and removed. */
#define SH_DISK_TOOLS_LEGACY_MARKER ".fx-bc-disk-tools"
static inline int sh_disk_tools_seed(const char *programs,const char *record)
{
    char legacy[CFG_PATH_MAX],folder[CFG_PATH_MAX];
    int e=sh_join(legacy,sizeof(legacy),programs,SH_DISK_TOOLS_LEGACY_MARKER);
    if (!e) e=sh_join(folder,sizeof(folder),programs,"Accessories/System Tools"); /* l10n-ignore */
    if (e) return e;
    int done=sh_seed_record_check(record,legacy);
    if (done) return done<0 ? done : 0;
    for (unsigned k=0;k<FM_DISK_TOOL_COUNT;k++) {
        /* fx-iconaudit: the English name, shown translated by the Start menu (shell.c seeded_label), as the other seeded shortcuts. */
        e=sh_shortcut_add(folder,"/Programs/files",fm_disk_tools[k].label,fm_disk_tools[k].argument);
        if (e && e!=-EEXIST) return e;
    }
    return sh_seed_record_mark(record);
}
#endif
