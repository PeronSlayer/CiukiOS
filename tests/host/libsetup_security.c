/* fx-isocopy: use the existing process fixture's production credentials,
 * namespace, descriptions, syscall dispatcher and Setup metadata adapter.
 * Only scheduling/RAM and the source boot volume are host fixtures.
 * SPDX-License-Identifier: GPL-2.0-only */
#define FD_TABLE_STACK_TEST
#define NATIVE_DISK_TEST
#define rec_emit st_fixture_rec_emit
#define bootlog_capture st_fixture_bootlog_capture
#include "proc/files_test.c"
#undef rec_emit
#undef bootlog_capture
#include "libsetup_security.h"
#include "../../src/kernel/fs/owner.h"
#include "../../src/kernel/fs/native_namespace.h"

static struct vfs *transaction_vfs;
static struct owner_store installed_owners;
static struct policy_volume installed_policy;

void st_security_start(struct vfs *v, struct block_cache *shared_cache, const char *boot)
{
    ram=calloc(HOST_PAGES,PAGE_SIZE); CHECK(ram);
    controller.state=T_RUNNING; g_current=&controller; proc_init();
    CHECK(!fake_open(&disk[0],boot));
    CHECK(!fat_mount(&volumes[0],shared_cache,&disk[0].dev,0,disk[0].dev.capacity,true));
    CHECK(!vfs_attach(v,2,&volumes[0]));
    CHECK(!files_attach(v,&space)); transaction_vfs=v;
    client_thread=make_process(proc_supervisor(),&client);
    g_current=client_thread->task; g_current->state=T_RUNNING;
    client->cwd=space->root; px_retain(client->cwd);
    client->cwd_retain=px_retain; client->cwd_release=px_release;
    client->setup_capability=true; client->subject->role=CIUKI_SECURITY_ROLE_SETUP;
    setup_test_mode=true;
    CHECK(security_device_setup(client));
}
int st_security_open(const char *path,unsigned flags)
{ return file_open(client,path,flags,0666); }
static int transaction_io(int fd,void *data,unsigned bytes,bool write)
{
    size_t done=0; vfs_lock(transaction_vfs,0);
    int e=file_io_locked(file_fd(client,fd),data,bytes,write,false,0,&done);
    vfs_unlock(transaction_vfs); return done ? (int)done : e;
}
int st_security_read(int fd,void *data,unsigned bytes)
{ return transaction_io(fd,data,bytes,false); }
int st_security_write(int fd,const void *data,unsigned bytes)
{ return transaction_io(fd,(void *)data,bytes,true); }
int st_security_seek(int fd,unsigned long long offset)
{ int64_t result; return locked_seek(file_fd(client,fd),(int64_t)offset,SEEK_SET,&result); }
int st_security_sync(int fd) { return locked_sync(file_fd(client,fd)); }
int st_security_close(int fd) { return file_close(client,fd); }
int st_security_mkdir(const char *path)
{ put_path(USER,path); return call(CIUKI_SYS_MKDIR,USER,0777,0,0,0); }
int st_security_devctl(int fd,unsigned op,void *data,unsigned bytes)
{
    CHECK(bytes==sizeof(struct ciuki_setup_fat));
    CHECK(!ua_write(client->memory,USER,data,bytes));
    int e=call(CIUKI_SYS_DEVCTL,(uint32_t)fd,op,USER,bytes,0);
    if(!e) CHECK(!ua_read(client->memory,data,USER,bytes));
    return e;
}
int st_security_rename(const char *from,const char *to)
{ put_path(USER,from); put_path(USER2,to); return call(CIUKI_SYS_RENAME,USER,USER2,0,0,0); }
int st_security_unlink(const char *path)
{ put_path(USER,path); return call(CIUKI_SYS_UNLINK,USER,0,0,0,0); }

static void metadata_denials(int fd,struct ciuki_setup_fat original)
{
    struct ciuki_setup_fat q=original;
    /* A read description still cannot write data or gain general META. */
    vfs_lock(transaction_vfs,0);
    CHECK(file_description_authorize_locked(file_fd(client,fd),POLICY_META)==-EACCES);
    vfs_unlock(transaction_vfs);
    CHECK(st_security_write(fd,"x",1)==-EBADF);
    setup_test_mode=false;
    CHECK(st_security_devctl(fd,CIUKI_SETUP_FAT_ATTRIB,&q,sizeof(q))==-EPERM);
    CHECK(st_security_devctl(fd,CIUKI_SETUP_FAT_CREATE,&q,sizeof(q))==-EPERM);
    CHECK(st_security_devctl(fd,CIUKI_SETUP_FAT_VERIFY_ALIAS,&q,sizeof(q))==-EPERM);
    setup_test_mode=true; client->setup_capability=false;
    CHECK(st_security_devctl(fd,CIUKI_SETUP_FAT_ATTRIB,&q,sizeof(q))==-EPERM);
    CHECK(st_security_devctl(fd,CIUKI_SETUP_FAT_CREATE,&q,sizeof(q))==-EPERM);
    CHECK(st_security_devctl(fd,CIUKI_SETUP_FAT_VERIFY_ALIAS,&q,sizeof(q))==-EPERM);
    client->setup_capability=true; client->subject->role=0;
    CHECK(st_security_devctl(fd,CIUKI_SETUP_FAT_ATTRIB,&q,sizeof(q))==-EPERM);
    CHECK(st_security_devctl(fd,CIUKI_SETUP_FAT_CREATE,&q,sizeof(q))==-EPERM);
    CHECK(st_security_devctl(fd,CIUKI_SETUP_FAT_VERIFY_ALIAS,&q,sizeof(q))==-EPERM);
    client->subject->role=CIUKI_SECURITY_ROLE_SETUP;
    client->subject->credential.uid=1000;
    CHECK(st_security_devctl(fd,CIUKI_SETUP_FAT_ATTRIB,&q,sizeof(q))==-EPERM);
    CHECK(st_security_devctl(fd,CIUKI_SETUP_FAT_CREATE,&q,sizeof(q))==-EPERM);
    CHECK(st_security_devctl(fd,CIUKI_SETUP_FAT_VERIFY_ALIAS,&q,sizeof(q))==-EPERM);
    client->subject->credential.uid=0;
    q.mount_generation++;
    CHECK(st_security_devctl(fd,CIUKI_SETUP_FAT_ATTRIB,&q,sizeof(q))==-EAGAIN);
    q=original; q.chain_generation++;
    CHECK(st_security_devctl(fd,CIUKI_SETUP_FAT_ATTRIB,&q,sizeof(q))==-EAGAIN);
    q=original; q.attributes^=FAT_ATTR_DIR;
    CHECK(st_security_devctl(fd,CIUKI_SETUP_FAT_ATTRIB,&q,sizeof(q))==-EINVAL);
    /* P5 has sealed the installed volume. Even boot Setup cannot reopen
     * that write gate through its metadata operation. COPY already tested
     * successful attribute writes on every file and directory. */
    q=original; CHECK(st_security_devctl(fd,CIUKI_SETUP_FAT_ATTRIB,&q,sizeof(q))==-EROFS);
    if(file_fd(client,fd)->node->kind==PX_DIRECTORY) {
        q=(struct ciuki_setup_fat){.version=1,.size=sizeof(q),.attributes=32};
        snprintf(q.name,sizeof(q.name),"new entry.txt");
        CHECK(st_security_devctl(fd,CIUKI_SETUP_FAT_CREATE,&q,sizeof(q))==-EROFS);
        snprintf(q.name,sizeof(q.name),"nested/new.txt");
        CHECK(st_security_devctl(fd,CIUKI_SETUP_FAT_CREATE,&q,sizeof(q))==-EINVAL);
        memset(q.name,'x',sizeof(q.name));
        CHECK(st_security_devctl(fd,CIUKI_SETUP_FAT_CREATE,&q,sizeof(q))==-EINVAL);
        snprintf(q.name,sizeof(q.name),"new entry.txt");memset(q.alias,'x',sizeof(q.alias));
        CHECK(st_security_devctl(fd,CIUKI_SETUP_FAT_CREATE,&q,sizeof(q))==-EINVAL);
    }
}
void st_security_verify(void)
{
    /* During COPY E: is deliberately unbound, as storage_publish_locked
     * publishes it. Install the same native policy used on installed boot.
     * Shared data has no per-file creator owner; profiles are provisioned
     * separately by ACCOUNT from the transaction's origin-2 seed. */
    CHECK(!transaction_vfs->policy[4]);
    CHECK(native_layout_probe(transaction_vfs,4)==1);
    installed_owners=(struct owner_store){.volume=31,.ready=true};
    CHECK(!policy_native_prepare(&installed_policy,31,73,&installed_owners));
    installed_policy.ready=true;
    vfs_lock(transaction_vfs,0);
    CHECK(!policy_bind_locked(transaction_vfs,4,&installed_policy));
    vfs_unlock(transaction_vfs);
    const char *doc="/mnt/e/CiukiOS/Shared/Documents/Readme.txt";
    int fd=st_security_open(doc,O_RDONLY); CHECK(fd>=0);
    struct ciuki_setup_fat q={.version=1,.size=sizeof(q),.cluster_index=CIUKI_SETUP_INDEX_NONE};
    CHECK(!st_security_devctl(fd,CIUKI_SETUP_FAT_QUERY,&q,sizeof(q)));
    metadata_denials(fd,q); CHECK(!st_security_close(fd));
    fd=st_security_open("/mnt/e/CiukiOS/System/tests/high/longname hint.txt",O_RDONLY);CHECK(fd>=0);
    q=(struct ciuki_setup_fat){.version=1,.size=sizeof(q),.cluster_index=CIUKI_SETUP_INDEX_NONE};
    CHECK(!st_security_devctl(fd,CIUKI_SETUP_FAT_VERIFY_ALIAS,&q,sizeof(q)));
    CHECK(!strcmp(q.alias,"L~999999.TXT"));CHECK(!st_security_close(fd));
    fd=st_security_open("/mnt/e/CiukiOS/Shared/Documents",O_RDONLY); CHECK(fd>=0);
    q=(struct ciuki_setup_fat){.version=1,.size=sizeof(q),.cluster_index=CIUKI_SETUP_INDEX_NONE};
    CHECK(!st_security_devctl(fd,CIUKI_SETUP_FAT_QUERY,&q,sizeof(q)));
    metadata_denials(fd,q); CHECK(!st_security_close(fd));
    setup_test_mode=false; client->setup_capability=false; client->subject->role=0;
    /* The next installed boot opens the clean FAT write session and binds
     * its native policy. Exercise that real FAT gate before user I/O. */
    vfs_lock(transaction_vfs,vfs_drive_mask(4));
    CHECK(!VFS_IO(transaction_vfs,fat_enable_write(transaction_vfs->volumes[4])));
    vfs_unlock(transaction_vfs);
    struct ciuki_credential *c=&client->subject->credential;
    c->uid=1000; c->primary_gid=CIUKI_GID_USERS; c->group_count=1; c->groups[0]=CIUKI_GID_USERS;
    fd=st_security_open(doc,O_RDWR); CHECK(fd>=0);
    CHECK(!st_security_close(fd));
    const char *fresh="/mnt/e/CiukiOS/Shared/Documents/ordinary.txt";
    fd=st_security_open(fresh,O_RDWR|O_CREAT|O_EXCL); CHECK(fd>=0);
    CHECK(st_security_write(fd,"shared",6)==6); CHECK(!st_security_close(fd));
    CHECK(!st_security_rename(fresh,"/mnt/e/CiukiOS/Shared/Documents/renamed.txt"));
    CHECK(!st_security_unlink("/mnt/e/CiukiOS/Shared/Documents/renamed.txt"));
    CHECK(st_security_open("/mnt/e/CiukiOS/Shared/Desktop/planted.lnk",O_WRONLY|O_CREAT)==-EACCES);
    CHECK(st_security_open("/mnt/e/CiukiOS/System/planted.bin",O_WRONLY|O_CREAT)==-EACCES);
    CHECK(st_security_open("/mnt/e/CiukiOS/System/Security/provision.seed",O_RDONLY)==-EACCES);
    put_path(USER,"/mnt/e/CiukiOS/Shared/Documents");
    CHECK(call(CIUKI_SYS_RMDIR,USER,0,0,0,0)==-EACCES);
    c->uid=501; c->primary_gid=CIUKI_GID_GUESTS; c->groups[0]=CIUKI_GID_GUESTS;
    fd=st_security_open(doc,O_RDONLY); CHECK(fd>=0); CHECK(!st_security_close(fd));
    CHECK(st_security_open(doc,O_WRONLY)==-EACCES);
    CHECK(st_security_mkdir("/mnt/e/CiukiOS/Shared/Documents/guest")==-EACCES);
    puts("PASS fx-isocopy security: boot/role/capability/uid, retained READ grant, generation/type checks; installed SHARED Users modify, Guest reads, protected anchors unchanged");
}
void st_security_stop(void)
{
    all_closed(); stop_collect(client); files_detach(transaction_vfs);
    if(transaction_vfs->policy[4]) {
        vfs_lock(transaction_vfs,0); policy_unbind_locked(transaction_vfs,4); vfs_unlock(transaction_vfs);
    }
    native_layout_release(transaction_vfs);
    CHECK(!vfs_detach(transaction_vfs,2));
    fake_close(&disk[0]);
    kfree(supervisor_task); supervisor_task=0;
    CHECK(!pages_used && !heap_blocks); free(ram); ram=0;
}
