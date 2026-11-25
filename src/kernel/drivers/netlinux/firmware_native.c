/* Firmware file-service binding, no embedded payload.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/folder_path.h>
#include <ciuki/ledger.h>
#include "../../fs/vfs_table_pages.h"
#include "internal.h"
struct nlc_firmware_blob {size_t bytes;u8 data[];};
static void native_release(void *cookie,void *handle)
{
    struct nlc_linux *c=cookie;
    if(!c || handle!=c->firmware_blob || !handle) {nlc_linux_warn(true);return;}
    struct nlc_firmware_blob *blob=handle;c->firmware_blob=0;
    kpages_free_owner(blob,sizeof(*blob)+blob->bytes,MM_NET);
}
static int native_load(void *cookie,const char *name,const u8 **bytes,size_t *size,void **handle)
{
    struct nlc_linux *c=cookie;
    *bytes=0;*size=0;*handle=0;
    if(!c || c!=nlc_linux_active || !c->firmware_vfs)return -ENOENT;
    if(c->firmware_blob)return -EBUSY;
    u32 flags=irq_save();irq_restore(flags);
    if(!(flags&0x200) || c->lock_depth)return -EBUSY;
    char path[128];
    if(!folder_path(path,sizeof(path),"C:",FOLDER_ID_FIRMWARE,name))return -ENAMETOOLONG;
    struct vfs_table *table=0;int fd=-1;
    int e=vfs_table_open(c->firmware_vfs,&table,2);
    if(!e) {fd=vfs_open(table,path,VFS_READ,VFS_DENY_WRITE,0);if(fd<0)e=fd;}
    struct fat_entry info={0};
    if(!e)e=vfs_stat(table,path,&info);
    if(!e && (!info.size || info.size>64*1024 || (info.attr&0x10)))e=-EINVAL;
    struct nlc_firmware_blob *blob=0;
    if(!e) {
        blob=kpages_alloc_owner(sizeof(*blob)+info.size,MM_NET);
        if(!blob)e=-ENOMEM;else blob->bytes=info.size;
    }
    size_t done=0;
    if(!e)e=vfs_read(table,fd,blob->data,info.size,&done);
    if(!e && done!=info.size)e=-EIO;
    if(fd>=0) {int close=vfs_close(table,fd);if(!e)e=close;}
    vfs_table_close(&table);
    if(e) {if(blob)kpages_free_owner(blob,sizeof(*blob)+blob->bytes,MM_NET);return e;}
    c->firmware_blob=blob;*bytes=blob->data;*size=blob->bytes;*handle=blob;return 0;
}
int nlc_linux_firmware_bind(struct nlc_linux *c,struct vfs *vfs)
{
    if(!c || c!=nlc_linux_active)return -EINVAL;
    if(c->firmware_blob)return -EBUSY;
    c->firmware_vfs=vfs;c->firmware.load=native_load;
    c->firmware.release=native_release;c->firmware.cookie=c;return 0;
}
