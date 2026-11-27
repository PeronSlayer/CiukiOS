/* SPDX-License-Identifier: MIT -- native, unattended maintenance adapter. */
#ifndef CIUKI_FILES_MAINTENANCE_JOB_H
#define CIUKI_FILES_MAINTENANCE_JOB_H
#include "model.h"
#include <ciuki/abi.h>
enum { FM_MAINT_DEFRAG=1, FM_MAINT_SCANDISK, FM_MAINT_CLEANUP };
struct fm_maintenance_host {
    void *ctx;
    int (*defrag)(void *,int,struct ciuki_media_defrag *);
    int (*scandisk)(void *,unsigned,uint32_t,struct ciuki_scandisk *);
    void (*report)(void *,unsigned,int);
};
/* Only the supplied fixed-FAT mask is visited. Cleanup removes old temporary
 * files only; emptying the Recycle Bin still requires interactive consent.
 * Returns the first -errno while attempting every selected drive. */
int fm_maintenance_job(const struct fm_maintenance_host *,const struct fm_vfs *,
                       int tool,uint32_t mask,const uint32_t generations[26],int64_t now);
#endif
