/* SPDX-License-Identifier: GPL-2.0-only
 * Optional professional E-MU FPGA files. Consumer cards use emufx.c instead. */
#include <ciuki/kernel.h>
#include <ciuki/audio_backend.h>
#include <ciuki/cpu.h>
#include <ciuki/folder_path.h>
#include "../../fs/vfs_table_pages.h"
#include "internal.h"
static struct vfs *firmware_vfs;
void emu10k1_firmware_bind(struct vfs *v) {firmware_vfs=v;}
int emu_linux_firmware(const struct firmware **out,const char *name,struct device *dev)
{
    static const char *const allowed[]={"emu/hana.fw","emu/audio_dock.fw","emu/emu1010b.fw",
        "emu/micro_dock.fw","emu/emu0404.fw","emu/emu1010_notebook.fw"};
    if(!out || !name || !dev || dev->context!=emu_linux_active)return -EINVAL;
    *out=NULL;bool found=false;
    for(unsigned i=0;i<ARRAY_SIZE(allowed);i++)if(!strcmp(name,allowed[i]))found=true;
    if(!found)return -EINVAL;
    if(!firmware_vfs){dev->context->owner->reason="emu_fpga_firmware_unavailable";return -ENOENT;}
    char path[128];
    if(!folder_path(path,sizeof(path),"C:",FOLDER_ID_FIRMWARE,name))return -ENAMETOOLONG;
    struct vfs_table *table=NULL;int e=vfs_table_open(firmware_vfs,&table,2),fd=-1;
    struct fat_entry info={0};struct firmware *fw=NULL;void *data=NULL;
    if(!e){fd=vfs_open(table,path,VFS_READ,VFS_DENY_WRITE,0);if(fd<0)e=fd;}
    if(!e)e=vfs_stat(table,path,&info);
    if(!e && (!info.size || info.size>256*1024 || (info.attr&0x10)))e=-EINVAL;
    if(!e){fw=emu_linux_alloc(sizeof(*fw),true);data=emu_linux_alloc(info.size,false);if(!fw || !data)e=-ENOMEM;}
    size_t bytes=0;
    if(!e)e=vfs_read(table,fd,data,info.size,&bytes);
    if(!e && bytes!=info.size)e=-EIO;
    if(fd>=0){int close=vfs_close(table,fd);if(!e)e=close;}
    vfs_table_close(&table);
    if(e){emu_linux_free(data);emu_linux_free(fw);dev->context->owner->reason="emu_fpga_firmware_unavailable";return e;}
    *fw=(struct firmware){.size=bytes,.data=data};*out=fw;return 0;
}
