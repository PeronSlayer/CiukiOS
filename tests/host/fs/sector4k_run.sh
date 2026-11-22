#!/usr/bin/env bash
# fx-usbstick round 2 (I1): USB disks with 4 KiB logical blocks. Partition
# tables by `sfdisk --sector-size 4096` (GPT, and MBR with an extended
# partition), file systems by mkfs.fat -S 4096, mkfs.exfat -s 4096 and
# mkntfs -s 4096, test files by mcopy and ntfscp; superfloppies with 512-byte
# sectors for the refusals. tests/host/fs/test_sector4k.c mounts them with the
# production partition.c, fat.c, fs_ro.c, ntfs_fs.c and the exFAT port, writes,
# and checks the result with fsck.fat -n, fsck.exfat -n, mtools and ntfscat.
# Images are sparse files under build/host/sector4k/, removed after a pass.
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)"
w="$root/build/host/sector4k"
for tool in sfdisk mkfs.fat mkfs.exfat mkntfs mcopy ntfscp ntfscat fsck.fat fsck.exfat; do
    command -v "$tool" >/dev/null || { echo "sector4k: $tool missing" >&2; exit 1; }
done
rm -rf "$w"; mkdir -p "$w"; cd "$w"
printf 'hello from a 4 KiB-sector medium\n' >hello.txt
truncate -s 320M fat32_4k.part; mkfs.fat -F 32 -S 4096 -s 1 -n FAT4K fat32_4k.part >/dev/null 2>&1
mcopy -i fat32_4k.part hello.txt ::HELLO.TXT
truncate -s 64M fat16_4k.part; mkfs.fat -F 16 -S 4096 -s 1 -n FAT16K fat16_4k.part >/dev/null 2>&1
mcopy -i fat16_4k.part hello.txt ::HELLO.TXT
truncate -s 64M exfat4k.part; mkfs.exfat -q -s 4096 -L EX4K exfat4k.part >/dev/null 2>&1
truncate -s 64M ntfs4k.part; mkntfs -q -F -Q -s 4096 -c 4096 -L NTFS4K ntfs4k.part >/dev/null 2>&1
ntfscp -q ntfs4k.part hello.txt hello.txt >/dev/null
# Refusals and the Linux-accepted NTFS case (512-byte sector, 4 KiB cluster).
truncate -s 32M fat512.part; mkfs.fat -F 16 -S 512 -n FAT512 fat512.part >/dev/null 2>&1
mcopy -i fat512.part hello.txt ::HELLO.TXT
truncate -s 32M exfat512.part; mkfs.exfat -q -s 512 exfat512.part >/dev/null 2>&1
truncate -s 32M ntfs512c512.part; mkntfs -q -F -Q -s 512 -c 512 ntfs512c512.part >/dev/null 2>&1
truncate -s 32M ntfs512c4k.part; mkntfs -q -F -Q -s 512 -c 4096 ntfs512c4k.part >/dev/null 2>&1
ntfscp -q ntfs512c4k.part hello.txt hello.txt >/dev/null
# put IMAGE PART START_BLOCK: the partition's bytes at its 4 KiB block.
put() { dd if="$2" of="$1" bs=4096 seek="$3" conv=notrunc,sparse status=none; }
# rows IMAGE FS...: start and size (4 KiB blocks) of every non-extended
# partition as sfdisk reads them back, with the file system expected there.
rows() {
    local img=$1; shift
    sfdisk --sector-size 4096 --dump "$img" | sed -n 's/.*start= *\([0-9]*\), size= *\([0-9]*\), type=\([0-9a-fA-F-]*\).*/\1 \2 \3/p' |
        awk '$3 != "5" && $3 != "f" && $3 != "85" { print $1, $2 }' | paste -d' ' - <(printf '%s\n' "$@")
}
truncate -s $((116000 * 4096)) gpt4k.img
sfdisk --sector-size 4096 -q gpt4k.img >/dev/null <<'T'
label: gpt
start=256, size=16384, type=EBD0A0A2-B9E5-4433-87C0-68B6B72699C7
start=16640, size=81920, type=EBD0A0A2-B9E5-4433-87C0-68B6B72699C7
start=98560, size=16384, type=EBD0A0A2-B9E5-4433-87C0-68B6B72699C7
T
put gpt4k.img exfat4k.part 256; put gpt4k.img fat32_4k.part 16640; put gpt4k.img ntfs4k.part 98560
rows gpt4k.img exfat fat ntfs >gpt4k.rows
truncate -s $((50432 * 4096)) mbr4k.img
sfdisk --sector-size 4096 -q mbr4k.img >/dev/null <<'T'
label: dos
start=256, size=16384, type=7
start=16640, size=33280, type=5
start=16896, size=16384, type=e
start=33536, size=16384, type=7
T
put mbr4k.img exfat4k.part 256; put mbr4k.img fat16_4k.part 16896; put mbr4k.img ntfs4k.part 33536
rows mbr4k.img exfat fat ntfs >mbr4k.rows
mapfile -t port < <(bash "$root/src/kernel/fs/exfat/host_objects.sh")
nice -n 19 clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -ffunction-sections -fdata-sections -Wl,--gc-sections \
    -DFS_HOST -D_POSIX_C_SOURCE=200809L -pthread \
    -I "$root/src/kernel/include" -I "$root/src/kernel/fs" -I "$root/tests/host/fs" \
    "$root/src/kernel/fs/fs_port.c" "$root/src/kernel/fs/blkreq.c" "$root/src/kernel/fs/cache.c" \
    "$root/src/kernel/fs/partition.c" "$root/src/kernel/fs/path.c" "$root/src/kernel/fs/fat.c" \
    "$root/src/kernel/fs/fs_ro.c" "$root/src/kernel/fs/ntfs_fs.c" "$root/src/kernel/fs/ntfs_ro.c" \
    "$root/src/kernel/lib/fmt.c" "$root/tests/host/fs/fake.c" "${port[@]}" \
    "$root/tests/host/fs/test_sector4k.c" -o "$w/test_sector4k"
ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 nice -n 19 "$w/test_sector4k" "$w"
cd "$root"; rm -rf "$w"
echo "sector4k host tests: passed"
