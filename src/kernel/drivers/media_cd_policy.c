/* Optical class configuration, independent of caller registry privileges.
 * Only a fixed, validated removal-policy setting is persisted; no path or
 * arbitrary machine configuration is accepted. SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/files.h>
#include <ciuki/mm.h>
#include <ciuki/storage.h>
#include <ciuki/folder_path.h>
#include "../fs/vfs_table_pages.h"

static struct kmutex policy_mutex=KMUTEX_CLASS("cd-policy",KMUTEX_LEVEL_OUTER);
int media_cd_policy_devctl(struct storage *s,uint32_t address,uint32_t bytes,bool writable){
    struct ciuki_media_cd_policy r;
    if(bytes!=sizeof(r))return -EINVAL;
    int e=copy_from_user(&r,address,sizeof(r));if(e)return e;
    if(r.version!=CIUKI_MEDIA_CD_VERSION)return -EOPNOTSUPP;
    if(r.size!=sizeof(r)||r.operation>1||r.flags>1||(!r.operation&&r.flags))return -EINVAL;
    if(!s||!s->ready||s->stopped||r.slot>=STORAGE_DISKS||!s->optical_bindings[r.slot].device)return -ENODEV;
    if(r.operation&&!writable)return -EACCES;
    char leaf[]="CDPOL00.CFG",path[128];
    leaf[5]=(char)('0'+r.slot/10);leaf[6]=(char)('0'+r.slot%10);
    if(!folder_path(path,sizeof(path),"C:",FOLDER_ID_SETTINGS,leaf))return -EINVAL;
    struct vfs_table *table=0;
    kmutex_lock(&policy_mutex);
    e=vfs_table_open(&s->vfs,&table,2);
    if(!e){
        int fd=vfs_open(table,path,r.operation?VFS_WRITE|VFS_CREATE:VFS_READ,VFS_DENY_ALL,0);
        if(fd<0){if(!r.operation&&fd==-FS_ENOENT){r.flags=0;e=0;}else e=fd;}
        else{
            uint8_t data[9]={'C','D','P','1',(uint8_t)r.flags,0,0,0,0};size_t n=0;
            if(r.operation){
                e=vfs_write(table,fd,data,8,&n);
                if(!e&&n!=8)e=-FS_EIO;
                if(!e)e=vfs_truncate(table,fd,8);
                if(!e)e=vfs_commit(table,fd);
            }else{
                e=vfs_read(table,fd,data,sizeof(data),&n);
                if(!e&&(n!=8||memcmp(data,"CDP1",4)||data[4]>1||data[5]||data[6]||data[7]))e=-FS_EIO;
                if(!e)r.flags=data[4];
            }
            int closed=vfs_close(table,fd);if(!e)e=closed;
        }
        vfs_table_close(&table);
    }
    kmutex_unlock(&policy_mutex);
    return e?px_error(e):copy_to_user(address,&r,sizeof(r));
}
