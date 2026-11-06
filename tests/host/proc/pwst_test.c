/* Focused native Cleanup syscall regression on the production FAT/VFS.
 * SPDX-License-Identifier: GPL-2.0-only */
#define FD_TABLE_STACK_TEST
#include "files_test.c"
#include <ciuki/pager.h>
#include "../../../src/kernel/fs/pagefile.h"
static struct pagefile query_pagefile={.drive=3};
void pager_snapshot(struct pager_stats *out)
{ *out=(struct pager_stats){.state=PAGER_ACTIVE,.capacity=77,.free=66,.used=7,.reserved=4}; }
struct pagefile *storage_pagefile(void) { return &query_pagefile; }
static void test_data_startup_profiles(void)
{
    unsigned before=vfs.startup_queued;char block[4096];memset(block,0x35,sizeof(block));
    int fd=file_open(client,"/launch.dat",O_CREAT|O_RDWR,0600);CHECK(fd>=0);
    CHECK(io(fd,block,sizeof(block),true,false,0)==sizeof(block));CHECK(!file_close(client,fd));
    CHECK(vfs.startup_queued==before); /* writes never train a read profile */
    fd=file_open(client,"/launch.dat",O_RDONLY,0);CHECK(fd>=0);
    CHECK(io(fd,block,12,false,true,2048)==12);
    CHECK(io(fd,block,12,false,true,0)==12);
    CHECK(io(fd,block,12,false,true,2048)==12); /* duplicate cluster ignored */
    CHECK(!file_close(client,fd) && vfs.startup_queued==before+1);
    struct vfs_startup_hint *hint=&vfs.startup_queue[(vfs.startup_head+vfs.startup_count-1)%VFS_STARTUP_QUEUE];
    CHECK(hint->count==2 && hint->order[0]==4 && hint->order[1]==0);
    struct vfs_table table;CHECK(!vfs_table_init(&vfs,&table,2));
    table.owner_type=VFS_OWNER_DOS;table.owner=71;
    int dos=vfs_open(&table,"C:/launch.dat",VFS_READ,VFS_DENY_NONE,0);CHECK(dos>=0);
    size_t done=0;uint64_t at=0;CHECK(!vfs_seek(&table,dos,1024,0,&at));
    CHECK(!vfs_read(&table,dos,block,12,&done) && done==12);
    CHECK(!vfs_close(&table,dos) && vfs.startup_queued==before+2);
    hint=&vfs.startup_queue[(vfs.startup_head+vfs.startup_count-1)%VFS_STARTUP_QUEUE];
    CHECK(hint->count==1 && hint->order[0]==2);vfs_table_destroy(&table);
    CHECK(vfs_startup_flush(&vfs,true)>=2 && vfs.startup_count==0);
    puts("PASS startup data: actual native/DOS read order, duplicate suppression, writes excluded, final-close publication and durable production log");
}
int main(int argc,char **argv)
{
    CHECK(argc==3);
    ram=calloc(HOST_PAGES,PAGE_SIZE); CHECK(ram);
    controller.state=T_RUNNING; g_current=&controller; proc_init();
    CHECK(!fake_open(&disk[0],argv[1]) && !fake_open(&disk[1],argv[2]));
    CHECK(!cache_init(&cache,0)); vfs_init(&vfs);
    for (unsigned i=0;i<2;i++) {
        CHECK(!fat_mount(&volumes[i],&cache,&disk[i].dev,0,disk[i].dev.capacity,true));
        CHECK(!vfs_attach(&vfs,volume_drive(i),&volumes[i]));
    }
    CHECK(!files_attach(&vfs,&space));
    client_thread=make_process(proc_supervisor(),&client); g_current=client_thread->task; g_current->state=T_RUNNING;
    client->cwd=space->root; px_retain(client->cwd); client->cwd_retain=px_retain; client->cwd_release=px_release;
    test_cleanup_remove_match();
    test_data_startup_profiles();
    int fd=file_open(client,"/dev/media",O_RDONLY,0);CHECK(fd>=0);
    struct ciuki_pager_status q={.version=1,.size=sizeof(q)};
    CHECK(!ua_write(client->memory,USER2,&q,sizeof(q)));
    CHECK(!call(CIUKI_SYS_DEVCTL,fd,MEDIA_GET_PAGER,USER2,sizeof(q),0));
    CHECK(!ua_read(client->memory,&q,USER2,sizeof(q)));
    CHECK(q.state==CIUKI_PAGER_ACTIVE && q.drive==3 && q.capacity_pages==77 && q.used_pages==7 && q.reserved_pages==4 && q.free_pages==66);
    q=(struct ciuki_pager_status){.version=1,.size=sizeof(q),.used_pages=1};
    CHECK(!ua_write(client->memory,USER2,&q,sizeof(q)));
    CHECK(call(CIUKI_SYS_DEVCTL,fd,MEDIA_GET_PAGER,USER2,sizeof(q),0)==-EINVAL);
    CHECK(call(CIUKI_SYS_DEVCTL,fd,MEDIA_GET_PAGER,USER2,sizeof(q)-1,0)==-EINVAL);
    CHECK(!file_close(client,fd));
    puts("PASS live pager query: copied native devctl, slots/drive, reserved payload and size validation");
    all_closed(); stop_collect(client);
    struct file_ledger ledger; files_snapshot(space,&ledger); CHECK(!ledger.descriptions && !ledger.pins);
    for (unsigned i=0;i<2;i++) CHECK(!vfs_detach(&vfs,volume_drive(i)));
    vfs_destroy(&vfs); cache_destroy(&cache);
    for (unsigned i=0;i<2;i++) { fake_reset(&disk[i]); fake_close(&disk[i]); }
    CHECK(!pages_used && heap_blocks==1); free(ram);
    puts("PASS pwst Cleanup: production syscall, no descriptors/pins/pages leaked"); return 0;
}
