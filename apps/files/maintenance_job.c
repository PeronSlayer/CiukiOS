/* SPDX-License-Identifier: MIT */
#include "maintenance_job.h"
#include "cleanup.h"
#include "disk_tools.h"
#include <errno.h>

static int defragment(const struct fm_maintenance_host *h,const struct fm_vfs *fs,unsigned drive,uint32_t generation)
{
    if (!h->defrag) return -ENOSYS;
    unsigned flags=CIUKI_DEFRAG_CHECK;
    (void)fm_defrag_settings_load(fs,&flags);
    struct ciuki_media_defrag r={.version=CIUKI_MEDIA_VERSION,.size=sizeof(r),.drive=drive,.generation=generation,.flags=flags};
    int e=h->defrag(h->ctx,0,&r);
    unsigned restarts=0;
    while (!e && !r.finished) {
        e=h->defrag(h->ctx,1,&r);
        if (e==-EAGAIN && restarts++<16) e=h->defrag(h->ctx,0,&r);
    }
    return e;
}
static int clean(const struct fm_vfs *fs,unsigned drive,int64_t now)
{
    struct fm_cleanup *job=NULL;
    int e=fm_cleanup_scan(fs,(char)('A'+drive),now,&job);
    if (!e) e=fm_cleanup_start(job,FM_CLEAN_MASK(FM_CLEAN_TEMP));
    while (!e) { int more=fm_cleanup_step(job); if (more<=0) { if (more<0) e=more; break; } }
    if (!e) { struct fm_cleanup_progress result; fm_cleanup_progress(job,&result); if (result.errors) e=result.first_error ? result.first_error : -EIO; }
    fm_cleanup_destroy(job); return e;
}
int fm_maintenance_job(const struct fm_maintenance_host *h,const struct fm_vfs *fs,int tool,uint32_t mask,
                       const uint32_t generations[26],int64_t now)
{
    if (!h || !fs || !generations || tool<FM_MAINT_DEFRAG || tool>FM_MAINT_CLEANUP || (mask&~0x03fffffcu)) return -EINVAL;
    if (!mask) return -ENODEV;
    int first=0;
    for (unsigned d=2;d<26;d++) if (mask&(1u<<d)) {
        int e;
        if (tool==FM_MAINT_DEFRAG) e=defragment(h,fs,d,generations[d]);
        else if (tool==FM_MAINT_CLEANUP) e=clean(fs,d,now);
        else {
            struct ciuki_scandisk result;
            e=h->scandisk ? h->scandisk(h->ctx,d,CIUKI_SCANDISK_FIX,&result) : -ENOSYS;
            /* A next-start request did not repair this drive in this run. */
            if (!e && (result.flags&CIUKI_SCANDISK_SCHEDULED)) e=-EAGAIN;
            if (!e && (result.result || ((result.flags&CIUKI_SCANDISK_ERRORS) && !(result.flags&CIUKI_SCANDISK_FIXED))))
                e=result.result ? result.result : -EIO;
        }
        if (!first && e) first=e;
        if (h->report) h->report(h->ctx,d,e);
    }
    return first;
}
