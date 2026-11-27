/* MBR/EBR enumeration and partition-tool orchestration, no writer.
 * SPDX-License-Identifier: MIT */
#include "diskmgmt.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>
static uint32_t rd32(const uint8_t *p)
{ return p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24; }
static int ext(unsigned t) { return t==5 || t==15 || t==0x85; }
static int add(struct dm_snapshot *s,struct dm_region r)
{ if (s->count==DM_REGIONS) return -ENOSPC; s->region[s->count++]=r; return 0; }
static int order(const void *a,const void *b)
{
    const struct dm_region *x=a,*y=b;
    if (x->disk!=y->disk) return x->disk<y->disk ? -1 : 1;
    if (x->start!=y->start) return x->start<y->start ? -1 : 1;
    return y->container-x->container;
}
static int gaps(struct dm_snapshot *s,unsigned disk,uint32_t low,uint32_t high,int logical,const struct pt_table *t)
{
    uint32_t cursor=low;
    /* The caller has added sorted occupied extents. EBR sectors themselves
     * are reserved even when their first logical entry has been deleted. */
    while (cursor<high) {
        uint32_t next=high,end=cursor;
        for (unsigned i=0;i<s->count;i++) {
            struct dm_region *r=&s->region[i];
            if (r->disk!=disk || r->free || r->logical!=logical || (logical && r->container)) continue;
            if (r->start<=cursor && r->sectors>cursor-r->start && r->start+r->sectors>end) end=r->start+r->sectors;
            if (r->start>cursor && r->start<next) next=r->start;
        }
        if (logical) for (unsigned i=1;i<t->count;i++) {
            if (t->lba[i]==cursor && cursor+1>end) end=cursor+1;
            if (t->lba[i]>cursor && t->lba[i]<next) next=t->lba[i];
        }
        if (end>cursor) { cursor=end; continue; }
        uint32_t start=(cursor+2047u)&~2047u;
        /* Subsequent logical drives need a new EBR immediately before the
         * data; do not place it in the preceding allocated extent. */
        if (logical && start==cursor && cursor!=low) start+=2048;
        if (start<next) {
            int e=add(s,(struct dm_region){.disk=disk,.start=start,.sectors=next-start,.free=1,.logical=logical}); if(e)return e;
        }
        cursor=next;
    }
    return 0;
}
int dm_collect(struct dm_snapshot *s,int (*space)(char,uint64_t *))
{
    memset(s,0,sizeof(*s));
    struct pt_table *t=malloc(sizeof(*t)); if(!t)return -ENOMEM;
    int error=0;
    for (unsigned d=0;d<DISK_SLOTS;d++) {
        struct disk_entry *disk=&s->disk[d];
        int e=disk_probe(d,disk); if(e) { if(d==0)error=e; continue; }
        if (!disk->present) continue;
        e=pt_read(d,t); if(e) { disk->table_error=true; continue; }
        unsigned ordinal=0;
        for (unsigned i=0;i<t->count;i++) for (unsigned k=0;k<(i ? 1u : 4u);k++) {
            const uint8_t *p=t->sector[i]+446+k*16; if(!p[4])continue;
            int container=ext(p[4]);
            struct dm_region r={.disk=d,.number=i ? i+4 : k+1,.start=t->lba[i]+rd32(p+8),.sectors=rd32(p+12),
                .logical=i!=0,.container=container,.active=p[0]==0x80,.system=d==0 && !i && !k};
            r.filesystem=p[4]==0x0b || p[4]==0x0c ? 32 : p[4]==0x0e || p[4]==6 || p[4]==4 ? 16 : p[4]==1 ? 12 : p[4]==7 ? 7 : 0;
            if (!container) {
                ordinal++;
                for (unsigned v=0;v<disk->volumes;v++) if(disk->volume[v].partition==ordinal) {
                    const struct disk_volume *vol=&disk->volume[v]; r.letter=vol->letter; r.mounted=!vol->unmounted;
                    memcpy(r.label,vol->label,sizeof(r.label));
                    if (r.mounted && space && !space(r.letter,&r.available)) r.space_known=1;
                }
                if(!r.mounted && (r.filesystem==12 || r.filesystem==16 || r.filesystem==32)) {
                    unsigned family=0;char label[12]={0};
                    if(!pt_info(d,r.start,r.sectors,&family,label)) {
                        r.unformatted=!family;
                        if(family) { r.filesystem=family;memcpy(r.label,label,12); }
                    }
                }
            }
            if ((e=add(s,r))) { error=e; break; }
        }
        uint32_t limit=(uint32_t)(disk->id.sectors<DISK_LBA28 ? disk->id.sectors : DISK_LBA28);
        if (!error && limit>2048) error=gaps(s,d,2048,limit,0,t);
        for(unsigned k=0;!error && k<4;k++) {
            const uint8_t *p=t->sector[0]+446+k*16;
            if (ext(p[4])) error=gaps(s,d,rd32(p+8)+1,rd32(p+8)+rd32(p+12),1,t);
        }
    }
    qsort(s->region,s->count,sizeof(s->region[0]),order); free(t);
    /* fx-diskresize: a request scheduled for, or refused at, the next start. */
    for (unsigned d=0;d<DISK_SLOTS;d++) if (s->disk[d].present) {
        struct ciuki_disk_resize r; memset(&r,0,sizeof(r)); r.action=CIUKI_RESIZE_STATUS;
        if (!pt_resize_status(d,&r)) { s->resize_state[d]=r.state; s->resize_error[d]=r.result; }
    }
    return error;
}
int dm_execute(const struct dm_request *q,int administrator,char *letter,int *restart)
{
    if (!administrator) return -EPERM;
    if (!q || q->op==DM_REFRESH || q->region.disk>=DISK_SLOTS) return -EINVAL;
    *letter=0; *restart=0;
    struct pt_table *t=malloc(sizeof(*t)); if(!t)return -ENOMEM;
    int e=pt_read(q->region.disk,t);
    if (!e && memcmp(&q->identity,&t->id,sizeof(t->id))) e=-EAGAIN;
    if (!e && (q->op==DM_DELETE || q->op==DM_FORMAT) &&
        (q->region.free || q->region.system || q->region.active || (q->op==DM_FORMAT && q->region.mounted))) e=-EBUSY;
    if (!e && q->op==DM_CREATE) {
        if (!q->region.free || !q->sectors || q->sectors>q->region.sectors ||
            (q->region.logical && q->kind!=PT_LOGICAL) || (!q->region.logical && q->kind==PT_LOGICAL)) e=-EINVAL;
        t->large=true;
        if (!e) e=pt_create(t,q->kind,q->region.start,q->sectors);
        /* Disk Management always creates FAT32 data partitions. FDISK's
         * historical Y/N threshold remains unchanged. */
        if (!e && q->kind!=PT_EXTENDED) for(unsigned i=0;i<t->count;i++) for(unsigned k=0;k<(i ? 1u : 4u);k++) {
            uint8_t *p=t->sector[i]+446+k*16;
            if (p[4] && !ext(p[4]) && t->lba[i]+rd32(p+8)==q->region.start) p[4]=0x0c;
        }
        if (!e) e=pt_commit(t);
    } else if (!e && q->op==DM_DELETE) { e=pt_delete(t,q->region.number); if(!e)e=pt_commit(t); }
    else if (!e && q->op==DM_FORMAT) e=pt_format_attach(t,q->region.start,q->region.sectors,32,q->flags,q->label,letter);
    else if (!e) e=-EINVAL;
    free(t);
    return e;
}

/* fx-diskresize: Resize/Move. QUERY answers the limits; RESIZE applies a
 * data volume now and schedules the system volume (or a busy data volume)
 * for the next start, as Partition Magic does for a locked drive. The same
 * extent as now withdraws a scheduled request. */
int dm_execute_resize(const struct dm_request *q,int administrator,struct dm_resize_answer *answer,int *restart)
{
    if (!administrator) return -EPERM;
    memset(answer,0,sizeof(*answer)); *restart=0;
    if (!q || (q->op!=DM_RESIZE && q->op!=DM_RESIZE_QUERY) || q->region.disk>=DISK_SLOTS || q->region.free ||
        q->region.container || (q->region.filesystem!=16 && q->region.filesystem!=32)) return -EINVAL;
    struct pt_table *t=malloc(sizeof(*t)); if(!t)return -ENOMEM;
    int e=pt_read(q->region.disk,t);
    if (!e && memcmp(&q->identity,&t->id,sizeof(t->id))) e=-EAGAIN;
    struct ciuki_disk_resize r; memset(&r,0,sizeof(r));
    r.start=q->region.start; r.sectors=q->region.sectors; r.new_start=q->new_start; r.new_sectors=q->sectors;
    if (q->op==DM_RESIZE_QUERY) r.action=CIUKI_RESIZE_QUERY;
    else if (q->new_start==q->region.start && q->sectors==q->region.sectors) r.action=CIUKI_RESIZE_CANCEL;
    else r.action=q->region.system ? CIUKI_RESIZE_SCHEDULE : CIUKI_RESIZE_APPLY;
    if (!e) e=pt_resize(t,&r);
    if (e==-EBUSY && r.action==CIUKI_RESIZE_APPLY && (r.flags&CIUKI_RESIZE_RESTART)) {
        r.action=CIUKI_RESIZE_SCHEDULE;
        e=pt_read(q->region.disk,t);
        if (!e) e=pt_resize(t,&r);
    }
    if (!e && r.action==CIUKI_RESIZE_SCHEDULE) *restart=1;
    answer->valid=!e || r.reason[0];
    answer->min_sectors=r.min_sectors; answer->max_sectors=r.max_sectors; answer->flags=r.flags;
    answer->cluster_bytes=r.cluster_bytes; answer->fat_type=r.fat_type; answer->drive=r.drive; answer->result=e;
    memcpy(answer->reason,r.reason,sizeof(answer->reason)); answer->reason[sizeof(answer->reason)-1]=0;
    free(t);
    return e;
}
