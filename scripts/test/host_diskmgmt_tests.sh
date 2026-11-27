#!/usr/bin/env bash
# Called by host_fs_tests.sh --diskmgmt, with its lock/sanitizer policy.
set -euo pipefail
out=build/host/fs/diskmgmt
command -v mkntfs >/dev/null
mkdir -p "$out"
python3 -B tests/host/fs/diskmgmt_fixture.py prepare "$out"
clang -DFS_HOST -D_POSIX_C_SOURCE=200809L -std=c17 -Wall -Wextra -Werror -g -O1 \
    -fsanitize=address,undefined -fno-omit-frame-pointer -pthread \
    -ffunction-sections -fdata-sections -Wl,--gc-sections \
    -Isrc/kernel/include -Isrc/kernel/fs -Isdk/libdisk/include \
    src/kernel/fs/fs_port.c src/kernel/fs/blkreq.c src/kernel/fs/cache.c src/kernel/fs/partition.c \
    src/kernel/fs/path.c src/kernel/fs/fat.c src/kernel/fs/vfs.c src/kernel/fs/fs_ro.c \
    src/kernel/fs/iso9660.c src/kernel/fs/ntfs_ro.c src/kernel/fs/ntfs_fs.c src/kernel/fs/mount.c \
    src/kernel/fs/disklease.c src/kernel/fs/pagefile.c src/kernel/drivers/blkpart.c src/kernel/lib/fmt.c \
    sdk/libdisk/disk.c sdk/libdisk/format.c sdk/libdisk/sha256.c \
    apps/systools/diskmgmt_model.c tests/host/fs/fake.c tests/host/fs/test_diskmgmt.c -o "$out/test"
"$out/test" "$out/disk.img" "$@"
python3 -B tests/host/fs/diskmgmt_fixture.py verify "$out"
rm -rf "$out"
python3 -B tests/host/desktop/test_diskmgmt.py
