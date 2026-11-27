/* VFS fixture drives the production file-service binding and cleanup.
 * SPDX-License-Identifier: GPL-2.0-only */
static unsigned file_opened,file_closed,file_tables,file_reads;
static int file_failure;
static unsigned file_size,file_attr;
static bool file_short;
int vfs_table_init(struct vfs *v,struct vfs_table *t,unsigned drive)
{T(v && t && drive==2);file_tables++;return 0;}
void vfs_table_destroy(struct vfs_table *t) {T(t && file_tables);file_tables--;}
int vfs_open(struct vfs_table *t,const char *path,unsigned access,enum vfs_share share,u8 attr)
{
    T(t && strstr(path,"/rtl_nic/rtl8168d-1.fw"));T(access==VFS_READ && share==VFS_DENY_WRITE && !attr);
    if(file_failure==1)return -ENOENT;file_opened++;return 3;
}
int vfs_stat(struct vfs_table *t,const char *path,struct fat_entry *entry)
{T(t && path);if(file_failure==2)return -EIO;entry->size=file_size;entry->attr=(u8)file_attr;return 0;}
int vfs_read(struct vfs_table *t,int fd,void *data,size_t bytes,size_t *done)
{T(t && fd==3 && data && bytes==file_size);file_reads++;*done=0;if(file_failure==3)return -EIO;memset(data,0x5a,bytes);*done=bytes-(file_short?1:0);return 0;}
int vfs_close(struct vfs_table *t,int fd)
{T(t && fd==3 && file_opened>file_closed);file_closed++;return file_failure==4 ? -EIO : 0;}
static void file_tests(void)
{
    init();struct vfs *v=(void *)&model;
    T(!nlc_linux_firmware_bind(&context,v));
    const struct firmware *f=0;
    file_size=4;
    T(!request_firmware(&f,"rtl_nic/rtl8168d-1.fw",&context.pci.dev));
    T(f && f->size==4 && f->data[0]==0x5a && context.firmware_blob);
    T(nlc_linux_firmware_bind(&context,0)==-EBUSY);
    const struct firmware *other=0;
    T(request_firmware(&other,"rtl_nic/rtl8168d-1.fw",&context.pci.dev)==-EBUSY);
    release_firmware(f);T(!context.firmware_blob && !allocations);
    for(file_failure=1;file_failure<=4;file_failure++) {
        T(request_firmware(&f,"rtl_nic/rtl8168d-1.fw",&context.pci.dev)<0);
        T(!f && !context.firmware_blob && !file_tables && file_opened==file_closed && !allocations);
    }
    file_failure=0;file_short=true;
    T(request_firmware(&f,"rtl_nic/rtl8168d-1.fw",&context.pci.dev)==-EIO);file_short=false;
    for(unsigned i=0;i<3;i++) {
        file_size=i==0 ? 0 : i==1 ? 65537 : 4;file_attr=i==2 ? 0x10 : 0;
        T(request_firmware(&f,"rtl_nic/rtl8168d-1.fw",&context.pci.dev)==-EINVAL);
    }
    file_attr=0;file_size=65536;
    T(!request_firmware(&f,"rtl_nic/rtl8168d-1.fw",&context.pci.dev));
    T(f->size==65536 && f->data[65535]==0x5a);
    T(!file_tables && file_opened==file_closed && file_reads==5);
    nlc_linux_release(&context);T(!allocations && !context.firmware_blob);nlc_linux_leave(&context);
}
