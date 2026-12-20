/* SYSTEM-owned ISA ForcedConfig. Two slots retain a valid previous CKCM
 * across a torn replacement. No foreign driver runs in this path.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "isa_kernel.h"
#include <ciuki/kernel.h>
#include <ciuki/desktop.h>
#include <ciuki/folder_path.h>
#include "../fs/sysvc.h"
#include "../fs/vfs.h"
#include "../../../sdk/pe/pe.h"
#define SLOT_BYTES (48u+NDIS_CM_RECORD_BYTES)
struct isa_store_work {
    struct vfs_table table;
    unsigned drive;
    char path[FS_PATH_BYTES];
    uint8_t slot[2][SLOT_BYTES];
    uint32_t sequence[2];
};
static uint8_t store_busy;
static uint32_t checksum(const uint8_t *p)
{
    uint32_t h=2166136261u;
    for(unsigned i=0;i<SLOT_BYTES-4;i++) h=(h^p[i])*16777619u;
    return h;
}
static int slot_path(struct isa_store_work *w,const struct ndis_isa_identity *id,unsigned slot)
{
    char name[64],attempt[16];uint16_t vendor,product;
    if(!ndis_isa_attempt_id(id,attempt,&vendor,&product)) return -EINVAL;
    ksnprintf(name,sizeof(name),"isa-%s-%04x%04x-%u.ckcm",attempt,vendor,product,slot);
    return sysvc_folder_path(w->path,w->drive,FOLDER_ID_SETTINGS,name,NULL);
}
static int slot_read(struct isa_store_work *w,const struct ndis_isa_identity *id,unsigned slot)
{
    uint32_t key[8];if(!ndis_isa_device_key(id,key)) return -EINVAL;
    int e=slot_path(w,id,slot);if(e) return e;
    int fd=vfs_open(&w->table,w->path,VFS_READ,VFS_DENY_WRITE,0);
    if(fd<0) return sysvc_error(fd);
    struct fat_entry stat;uint64_t position;size_t got=0;
    uint8_t *p=w->slot[slot];
    e=sysvc_error(vfs_handle_stat(&w->table,fd,&stat,&position));
    if(!e && stat.size!=SLOT_BYTES) e=-EILSEQ;
    if(!e) e=sysvc_error(vfs_read(&w->table,fd,p,SLOT_BYTES,&got));
    if(!e && got!=SLOT_BYTES) e=-EIO;
    int closed=sysvc_error(vfs_close(&w->table,fd));if(!e) e=closed;
    if(e) return e;
    char device[64];uint32_t flags;struct ndis_cm_assignment a;
    if(memcmp(p,"CKCS",4) || pe_u32(p+4)!=1 || !pe_u32(p+8) || memcmp(p+12,key,sizeof(key)) ||
       pe_u32(p+SLOT_BYTES-4)!=checksum(p) ||
       !ndis_cm_record_read(p+44,NDIS_CM_RECORD_BYTES,device,&flags,&a) ||
       strncmp(device,id->device_id,sizeof(device))) return -EILSEQ;
    w->sequence[slot]=pe_u32(p+8);return 0;
}
static int settings(const struct ndis_isa_identity *id,uint32_t *flags,struct ndis_cm_assignment *a,bool write)
{
    if(!id || !flags || !a || (*flags&~NDIS_CM_RECORD_FORCED)) return -EINVAL;
    if(__atomic_test_and_set(&store_busy,__ATOMIC_ACQUIRE)) return -EBUSY;
    struct isa_store_work *w=desktop_buffer_alloc(sizeof(*w),MM_IO_REQUEST);
    int e=w?0:-ENOMEM;bool table=false;
    if(w) memset(w,0,sizeof(*w));
    if(!e) { e=sysvc_table(&w->table,NULL,&w->drive);table=!e; }
    int errors[2]={-ENOENT,-ENOENT};
    if(!e) for(unsigned i=0;i<2;i++) {
        errors[i]=slot_read(w,id,i);
        if(errors[i] && errors[i]!=-ENOENT && errors[i]!=-ENOTDIR && errors[i]!=-EILSEQ) { e=errors[i];break; }
    }
    unsigned newest=w && w->sequence[1]>w->sequence[0]?1u:0u;
    uint32_t sequence=w?w->sequence[newest]:0;
    if(!e && !write) {
        char device[64];
        if(!sequence) e=errors[0]==-EILSEQ || errors[1]==-EILSEQ?-EILSEQ:-ENOENT;
        else if(!ndis_cm_record_read(w->slot[newest]+44,NDIS_CM_RECORD_BYTES,device,flags,a)) e=-EILSEQ;
    }
    if(!e && write) {
        if(sequence==UINT32_MAX) e=-EOVERFLOW;
        unsigned target=sequence?newest^1u:0u;
        uint8_t *p=w->slot[target];memset(p,0,SLOT_BYTES);
        memcpy(p,"CKCS",4);pe_put32(p+4,1);pe_put32(p+8,sequence+1);
        uint32_t key[8];if(!ndis_isa_device_key(id,key)) e=-EINVAL;
        else memcpy(p+12,key,sizeof(key));
        if(!e && !ndis_cm_record_write(id->device_id,*flags,a,p+44)) e=-EINVAL;
        pe_put32(p+SLOT_BYTES-4,checksum(p));
        if(!e) e=sysvc_folder_path(w->path,w->drive,FOLDER_ID_SETTINGS,NULL,NULL);
        if(!e) { e=sysvc_error(vfs_mkdir(&w->table,w->path,0));if(e==-EEXIST) e=0; }
        if(!e) e=slot_path(w,id,target);
        int fd=e?e:vfs_open(&w->table,w->path,VFS_WRITE|VFS_CREATE|VFS_TRUNCATE,VFS_DENY_ALL,0);
        if(fd<0) { if(!e) e=sysvc_error(fd); }
        else {
            size_t done=0;e=sysvc_error(vfs_write(&w->table,fd,p,SLOT_BYTES,&done));
            if(!e && done!=SLOT_BYTES) e=-EIO;
            if(!e) e=sysvc_error(vfs_commit(&w->table,fd));
            int closed=sysvc_error(vfs_close(&w->table,fd));if(!e) e=closed;
        }
        if(!e) e=sysvc_error(vfs_flush_drive(&w->table,w->drive));
    }
    if(table) vfs_table_destroy(&w->table);
    if(w) desktop_buffer_free(w,sizeof(*w),MM_IO_REQUEST);
    __atomic_clear(&store_busy,__ATOMIC_RELEASE);return e;
}
int ndis_isa_settings_load(const struct ndis_isa_identity *id,uint32_t *flags,struct ndis_cm_assignment *a)
{ if(flags) *flags=0;return settings(id,flags,a,false); }
int ndis_isa_settings_save(const struct ndis_isa_identity *id,uint32_t flags,const struct ndis_cm_assignment *a)
{ return settings(id,&flags,(struct ndis_cm_assignment *)a,true); }
