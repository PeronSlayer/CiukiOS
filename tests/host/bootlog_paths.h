/* fx-folderids: the boot logs' logical (compatibility) spellings for tests that
 * read them through a real FAT/VFS, where the layout view or the plain layout-0
 * volume leads there; the kernel itself names them by the LOGS folder ID
 * (bootlog_path, ciuki/bootlog.h). SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_TEST_BOOTLOG_PATHS_H
#define CIUKI_TEST_BOOTLOG_PATHS_H
#define BOOTLOG_PATH "C:/SYSTEM/LOGS/BOOT.LOG"
#define BOOTLOG_PREVIOUS "C:/SYSTEM/LOGS/BOOT1.LOG"
#define BOOTLOG_OLDEST "C:/SYSTEM/LOGS/BOOT2.LOG"
#endif
