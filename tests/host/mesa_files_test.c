/* SPDX-License-Identifier: MIT
 * Focused native DRM/adjacent-node acceptance over the production POSIX
 * fixture. The full filesystem matrix remains in proc/files_test.c. */
#define FD_TABLE_STACK_TEST
#include "proc/files_test.c"
#undef FD_TABLE_STACK_TEST
int main(int argc,char **argv)
{
    CHECK(argc==3);setbuf(stdout,NULL);
    ram=calloc(HOST_PAGES,PAGE_SIZE);CHECK(ram);
    controller.state=T_RUNNING;g_current=&controller;proc_init();
    CHECK(!fake_open(&disk[0],argv[1]) && !fake_open(&disk[1],argv[2]));
    disk[0].undo_enabled=disk[1].undo_enabled=true;
    CHECK(!cache_init(&cache,0));vfs_init(&vfs);
    for(unsigned i=0;i<2;i++) {
        CHECK(!fat_mount(&volumes[i],&cache,&disk[i].dev,0,disk[i].dev.capacity,true));
        CHECK(!vfs_attach(&vfs,volume_drive(i),&volumes[i]));
    }
    CHECK(!files_attach(&vfs,&space));
    client_thread=make_process(proc_supervisor(),&client);g_current=client_thread->task;g_current->state=T_RUNNING;
    client->cwd=space->root;px_retain(client->cwd);client->cwd_retain=px_retain;client->cwd_release=px_release;
    test_com_nodes();test_lpt_nodes();test_drm_node();
    all_closed();stop_collect(client);
    struct file_ledger ledger;files_snapshot(space,&ledger);CHECK(!ledger.descriptions && !ledger.pins);
    for(unsigned i=0;i<2;i++) CHECK(!vfs_detach(&vfs,volume_drive(i)));
    vfs_destroy(&vfs);cache_destroy(&cache);
    for(unsigned i=0;i<2;i++) { fake_reset(&disk[i]);fake_close(&disk[i]); }
    CHECK(!pages_used && heap_blocks==1);free(ram);
    puts("DRM native node fixture: zero descriptors, pins, pages and leaked fixture allocations PASS");return 0;
}
