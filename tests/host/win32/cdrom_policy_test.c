/* R23: typed optical policy over production FAT/VFS, remounted from disk.
 * Only the block device, user-copy boundary and scheduler lock are fake.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/files.h>
#include <ciuki/storage.h>
#include <ciuki/ata.h>
#include "../fs/fake.h"
#include <stdio.h>

#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr,"FAIL %u: %s\n",__LINE__,#x); exit(1); } } while (0)
static unsigned checks;
static struct storage storage;
static struct fat_volume volume;
static struct ata_device optical;
static struct fake disk;
static struct ciuki_media_cd_policy request;
static bool locked;
enum { USER_RECORD=0x10000 };
extern int media_cd_policy_devctl(struct storage *,uint32_t,uint32_t,bool);

void kmutex_lock(struct kmutex *m) { CHECK(!locked&&!m->owner); locked=true;m->owner=(struct task *)1; }
void kmutex_unlock(struct kmutex *m) { CHECK(locked&&m->owner);m->owner=0;locked=false; }
int copy_from_user(void *p,uint32_t a,uint32_t n) {
    if(a!=USER_RECORD||n!=sizeof(request))return -EFAULT;
    memcpy(p,&request,n);return 0;
}
int copy_to_user(uint32_t a,const void *p,uint32_t n) {
    if(a!=USER_RECORD||n!=sizeof(request))return -EFAULT;
    memcpy(&request,p,n);return 0;
}
int px_error(int e) { return e==-FS_EQUARANTINED||e==-FS_EUCLEAN||e==-FS_ELOOP?-EIO:e; }
static int policy(unsigned operation,unsigned flags,bool writable) {
    request=(struct ciuki_media_cd_policy){CIUKI_MEDIA_CD_VERSION,sizeof(request),1,operation,flags};
    int e=media_cd_policy_devctl(&storage,USER_RECORD,sizeof(request),writable);
    CHECK(!locked);return e;
}
static void mount_disk(const char *path) {
    CHECK(!fake_open(&disk,path));
    CHECK(!cache_init(&storage.cache,0));
    CHECK(!fat_mount(&volume,&storage.cache,&disk.dev,0,disk.dev.capacity,true));
    vfs_init(&storage.vfs);CHECK(!vfs_attach(&storage.vfs,2,&volume));
    storage.ready=true;storage.optical_bindings[1].device=&optical;
}
static void unmount_disk(void) {
    CHECK(!vfs_detach(&storage.vfs,2));vfs_destroy(&storage.vfs);
    cache_destroy(&storage.cache);fake_close(&disk);
}
static void settings(bool corrupt) {
    struct vfs_table *t=calloc(1,sizeof(*t));CHECK(t);CHECK(!vfs_table_init(&storage.vfs,t,2));
    if(!corrupt){
        CHECK(!vfs_mkdir(t,"C:/System",0));CHECK(!vfs_mkdir(t,"C:/System/Settings",0));
    }else{
        int fd=vfs_open(t,"C:/System/Settings/CDPOL01.CFG",VFS_WRITE,VFS_DENY_NONE,0);CHECK(fd>=0);
        size_t n;CHECK(!vfs_write(t,fd,"BAD!",4,&n)&&n==4);CHECK(!vfs_commit(t,fd));CHECK(!vfs_close(t,fd));
    }
    vfs_table_destroy(t);free(t);
}
int main(int argc,char **argv) {
    CHECK(argc==2);mount_disk(argv[1]);
    CHECK(!policy(0,0,false)&&request.flags==0); /* missing settings defaults to orderly */
    settings(false);unsigned writes=disk.writes;
    CHECK(policy(1,1,false)==-EACCES&&disk.writes==writes);
    CHECK(!policy(1,1,true));CHECK(disk.writes>writes&&disk.flushes);
    CHECK(!policy(0,0,false)&&request.flags==1);
    unmount_disk();mount_disk(argv[1]);
    CHECK(!policy(0,0,false)&&request.flags==1); /* no process/global policy cache */
    CHECK(!policy(1,0,true));CHECK(!policy(0,0,false)&&request.flags==0);
    CHECK(policy(0,1,false)==-EINVAL);CHECK(policy(1,2,true)==-EINVAL);
    CHECK(policy(2,0,true)==-EINVAL);CHECK(!policy(0,0,false));
    request.slot=STORAGE_DISKS;CHECK(media_cd_policy_devctl(&storage,USER_RECORD,sizeof(request),true)==-ENODEV);
    request.slot=2;CHECK(media_cd_policy_devctl(&storage,USER_RECORD,sizeof(request),true)==-ENODEV);
    request.slot=1;request.version=0;CHECK(media_cd_policy_devctl(&storage,USER_RECORD,sizeof(request),true)==-EOPNOTSUPP);
    request.version=CIUKI_MEDIA_CD_VERSION;request.size--;
    CHECK(media_cd_policy_devctl(&storage,USER_RECORD,sizeof(request),true)==-EINVAL);
    CHECK(media_cd_policy_devctl(&storage,USER_RECORD,sizeof(request)-1,true)==-EINVAL);
    CHECK(media_cd_policy_devctl(&storage,0,sizeof(request),true)==-EFAULT);
    settings(true);CHECK(policy(0,0,false)==-EIO); /* corrupt persistence is not invented data */
    unmount_disk();
    printf("PASS R23 optical policy: %u checks, real FAT commit/remount, write grant, malformed records\n",checks);
    return 0;
}
