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
    qsort(s->region,s->count,sizeof(s->region[0]),order); free(t); return error;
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
        (q->region.free || q->region.system || q->region.active || q->region.mounted)) e=-EBUSY;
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
    else if (!e && q->op==DM_FORMAT) e=pt_format(t,q->region.start,q->region.sectors,32,q->flags,q->label);
    else if (!e) e=-EINVAL;
    free(t);
    if (!e && q->op==DM_FORMAT) {
        int scan=pt_rescan_target(q->region.disk,q->region.start,q->region.sectors,letter);
        if (scan==-EOPNOTSUPP) *restart=1;
        else if (scan) return scan;
    }
    return e;
}
