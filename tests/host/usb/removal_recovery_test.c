/* SPDX-License-Identifier: GPL-2.0-only
 * Actual USB detach/service -> shared storage/FAT cleanup over the BOT model. */
#define main usb_storage_fixture_main
#include "storage_test.c"
#undef main
#include "../fs/removal_recovery_fixture.h"

int main(int argc, char **argv)
{
    assert(argc == 4);
    for (unsigned i = 2; i < 4; i++) { /* FAT16 and FAT32 register fault markers. */
        setup(argv[i], false); mount_device();
        struct storage *s = storage_get();
        struct fat_volume *volume = &s->volumes[4].fat;
        removal_recovery_arm(volume);
        struct vfs_table table; assert(!vfs_table_init(&s->vfs, &table, 5));
        int handle = vfs_open(&table, "E:/SHORT.BIN", VFS_READ | VFS_WRITE, VFS_DENY_NONE, 0);
        assert(handle >= 0);
        unsigned writes = m.writes, flushes = m.flushes, commands = m.commands;
        m.connected = false; device()->present = false;
        usb_storage_detach(device()); usb_storage_service(&m.h);
        assert(!device()->storage.published && !s->vfs.volumes[4]);
        removal_recovery_check();
        char data[8]; size_t done;
        assert(vfs_read(&table, handle, data, sizeof(data), &done) == -FS_EIO);
        assert(vfs_write(&table, handle, "lost", 4, &done) == -FS_EIO);
        (void)vfs_close(&table, handle); vfs_table_destroy(&table);
        usb_storage_detach(device()); usb_storage_service(&m.h);
        assert(m.writes == writes && m.flushes == flushes && m.commands == commands);
        removal_recovery_disarm(); cleanup();
    }
    puts("PASS USB surprise removal: FAT16/FAT32 marker and owned overlay released once after loss; stale handles and repeated detach issue no media I/O");
    return 0;
}
