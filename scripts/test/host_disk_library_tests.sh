#!/usr/bin/env bash
# Shared production libdisk/native boundary regression groups.
# Invoked by host_fs_tests.sh with its lock, fixtures and sanitizer policy.
set -euo pipefail
group_libdisk() {
# f9-02: sdk/libdisk over the production lease code (disklease.c, mount.c,
# fat.c, cache.c) on file-backed disks. Oracles: build_image.py + mkfs.fat
# (libdisk_oracle.py), fsck.fat -n, mtools, the f1-22 corruption fixtures.
rm -rf build/host/fs/libdisk
python3 tests/host/libdisk_oracle.py --out build/host/fs/libdisk
python3 sdk/libdisk/gen_boot.py --out build/host/fs/libdisk/libdisk_boot.c
clang -DFS_HOST -D_POSIX_C_SOURCE=200809L -std=c17 -Wall -Wextra -Werror \
    -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer -pthread \
    -Isrc/kernel/include -Isrc/kernel/fs -Isdk/libdisk/include -Isdk/libdisk -Itests/host \
    src/kernel/fs/fs_port.c src/kernel/fs/blkreq.c src/kernel/fs/cache.c src/kernel/fs/partition.c \
    src/kernel/fs/path.c src/kernel/fs/fat.c src/kernel/fs/vfs.c src/kernel/fs/fs_ro.c src/kernel/fs/iso9660.c \
    src/kernel/fs/ntfs_fs.c src/kernel/fs/ntfs_ro.c src/kernel/fs/mount.c src/kernel/fs/pagefile.c src/kernel/fs/disklease.c \
    src/kernel/core/bootlog.c src/kernel/drivers/blkpart.c src/kernel/lib/sha256.c src/kernel/lib/fmt.c \
    sdk/libdisk/disk.c sdk/libdisk/format.c sdk/libdisk/sha256.c build/host/fs/libdisk/libdisk_boot.c \
    tests/host/fs/fake.c tests/host/libdisk_files.c tests/host/libdisk_test.c \
    -Wl,--wrap=storage_writer_start -o build/host/fs/libdisk_test
build/host/fs/libdisk_test build/host/fs/libdisk

}
host_run_group libdisk group_libdisk
group_native_disk() {
# The real native boundary: user copies/pins, process inheritance/death,
# raw dispatch and published-volume cold-read reservations after f9-01.
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -ffunction-sections -fdata-sections -Wl,--gc-sections \
    -DFS_HOST -D_POSIX_C_SOURCE=200809L -pthread -Isrc/kernel/include -Isrc/kernel/fs \
    tests/host/proc/disk_test.c tests/host/proc/signal_legacy.c tests/host/proc/desktop_legacy.c \
    src/kernel/fs/fs_port.c src/kernel/fs/blkreq.c src/kernel/fs/cache.c src/kernel/fs/path.c \
    src/kernel/fs/fat.c src/kernel/fs/vfs.c src/kernel/fs/fs_ro.c src/kernel/fs/iso9660.c \
    src/kernel/fs/partition.c src/kernel/fs/mount.c src/kernel/fs/disklease.c \
    src/kernel/drivers/blkpart.c src/kernel/drivers/disk_dev.c tests/host/fs/fake.c \
    -o build/host/fs/native_disk_test
build/host/fs/native_disk_test build/host/fs/fat32.img build/host/fs/libdisk/volume-1g.img
rm build/host/fs/native_disk_test

}
host_run_group native-disk group_native_disk
group_libdisk_native() {
clang -std=c17 -O1 -g -Wall -Wextra -Werror -D_POSIX_C_SOURCE=200809L \
    -fsanitize=address,undefined -Wno-macro-redefined -Isrc/kernel/include -Isdk/libdisk/include \
    -include unistd.h -include sdk/sysroot-overlay/include/ciuki/entropy.h -Dopen=capture_open \
    -c sdk/libdisk/native.c -o build/host/fs/libdisk-native.o
clang -std=c17 -O1 -g -Wall -Wextra -Werror -D_POSIX_C_SOURCE=200809L \
    -fsanitize=address,undefined -Isdk/libdisk/include tests/host/libdisk_native_test.c \
    build/host/fs/libdisk-native.o -o build/host/fs/libdisk-native-test
build/host/fs/libdisk-native-test
rm build/host/fs/libdisk-native.o build/host/fs/libdisk-native-test
}
host_run_group libdisk-native group_libdisk_native
host_run_group isosata-target python3 -B tests/host/isosata_target.py
group_libdisk_link() {
# Archive extraction is not exercised by directly linking the test objects.
for source in sdk/libdisk/disk.c sdk/libdisk/format.c sdk/libdisk/sha256.c build/host/fs/libdisk/libdisk_boot.c; do
    clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
        -Isrc/kernel/include -Isdk/libdisk/include -Isdk/libdisk -c "$source" \
        -o "build/host/fs/libdisk/$(basename "$source" .c).o"
done
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -Isdk/libdisk/include -DLIBDISK_LINK_BACKEND -c tests/host/libdisk_link_test.c \
    -o build/host/fs/libdisk/native.o
ar rcs build/host/fs/libdisk/libdisk.a build/host/fs/libdisk/*.o
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -Isdk/libdisk/include tests/host/libdisk_link_test.c -Lbuild/host/fs/libdisk -ldisk \
    -o build/host/fs/libdisk/link_test
build/host/fs/libdisk/link_test
rm -rf build/host/fs/libdisk build/host/fs/libdisk_test

}
host_run_group libdisk-link group_libdisk_link
