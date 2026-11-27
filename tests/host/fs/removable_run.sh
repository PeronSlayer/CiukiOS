#!/usr/bin/env bash
# fx-usbstick: removable media (GPT, MBR above LBA28, NTFS, exFAT) through the
# production mount path. Images: tests/host/fs/removable_fixtures.py.
set -euo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)"
out="$root/build/host/fs"
mkdir -p "$out"
export TMPDIR="$out" ASAN_OPTIONS=detect_leaks=0
python3 "$root/tests/host/fs/removable_fixtures.py"
sources=(
    "$root/src/kernel/fs/fs_port.c" "$root/src/kernel/fs/blkreq.c" "$root/src/kernel/fs/cache.c"
    "$root/src/kernel/fs/partition.c" "$root/src/kernel/fs/path.c"
    "$root/src/kernel/fs/fat.c" "$root/src/kernel/fs/vfs.c" "$root/src/kernel/fs/fs_ro.c" "$root/src/kernel/fs/iso9660.c"
    "$root/src/kernel/fs/ntfs_fs.c" "$root/src/kernel/fs/ntfs_ro.c" "$root/src/kernel/fs/mount.c"
    "$root/src/kernel/drivers/blkpart.c" "$root/src/kernel/lib/fmt.c" "$root/tests/host/fs/fake.c"
)
extra=() defines=()
# The ported Linux exFAT driver, when present (src/kernel/fs/exfat/host.sh
# prints its host object list; see tests/host/fs/exfat/).
if [[ -x "$root/src/kernel/fs/exfat/host_objects.sh" ]]; then
    mapfile -t extra < <("$root/src/kernel/fs/exfat/host_objects.sh")
    defines=(-DFX_EXFAT)
fi
nice -n 19 clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -ffunction-sections -fdata-sections -Wl,--gc-sections \
    -DFS_HOST -D_POSIX_C_SOURCE=200809L -pthread "${defines[@]}" \
    -I "$root/src/kernel/include" -I "$root/src/kernel/fs" \
    "${sources[@]}" "${extra[@]}" "$root/tests/host/fs/test_removable_media.c" -o "$out/test_removable_media"
"$out/test_removable_media" "$out/removable"
# fx-usbstick round 2: quick removal (fsck.fat/fsck.exfat/ntfsfix/ntfsinfo on
# the pulled sticks) and card readers without a card.
nice -n 19 clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -ffunction-sections -fdata-sections -Wl,--gc-sections \
    -DFS_HOST -D_POSIX_C_SOURCE=200809L -pthread "${defines[@]}" \
    -I "$root/src/kernel/include" -I "$root/src/kernel/fs" \
    "${sources[@]}" "${extra[@]}" "$root/tests/host/fs/removable_r2_test.c" -o "$out/removable_r2_test"
"$out/removable_r2_test" "$out/removable"
rm -rf "$out/removable"
rm "$out/test_removable_media" "$out/removable_r2_test"
