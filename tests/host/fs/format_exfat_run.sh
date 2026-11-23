#!/usr/bin/env bash
# fx-usbstick round 4: FORMAT /FS:EXFAT end to end. tests/host/fs/
# test_format_exfat.c formats these media through the production mount.c with
# the exfatprogs 1.4.5 mkfs.exfat port and the Linux exFAT port linked, as
# the kernel links them; each image is then checked here with fsck.exfat -n,
# fsck.fat -n, exfatlabel and mtools. Sparse images under build/host/fs/
# format-exfat/, removed after a pass.
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)"
w="$root/build/host/fs/format-exfat"
for tool in mkfs.exfat fsck.exfat exfatlabel mkfs.fat fsck.fat mtype mdir; do
    command -v "$tool" >/dev/null || { echo "format-exfat: $tool missing" >&2; exit 1; }
done
rm -rf "$w"; mkdir -p "$w"; cd "$w"
export TMPDIR="$w"
# mbr IMAGE TYPE: one primary partition at LBA 2048 to the end.
mbr() {
    python3 -I -c 'import os,struct,sys
p=sys.argv[1]; n=os.path.getsize(p)//512-2048
f=open(p,"r+b"); f.seek(446); f.write(bytes([0,0,0,0,int(sys.argv[2],16),0,0,0])+struct.pack("<II",2048,n))
f.seek(510); f.write(b"\x55\xaa"); f.close()' "$1" "$2"
}
truncate -s 64M blank64.img
truncate -s 64M fat32.img; mkfs.fat -F 32 -s 1 -n FAT32STICK fat32.img >/dev/null
truncate -s 129M mbr.img; mkfs.fat -F 32 -s 1 -h 2048 --offset 2048 mbr.img 131072 >/dev/null; mbr mbr.img 0c
truncate -s 129M mbr_linux.img; truncate -s 128M linux.part; mkfs.exfat -q -L LINUXEX linux.part >/dev/null
dd if=linux.part of=mbr_linux.img bs=1M seek=1 conv=notrunc,sparse status=none; rm linux.part; mbr mbr_linux.img 0c
truncate -s 64G big.img
truncate -s 512M blank4k.img
truncate -s 64M err.img
truncate -s 32M other.img; mkfs.fat -F 16 -n OTHER other.img >/dev/null
# fx-usbstick round 5: the 11-character labels and a 3 TiB disk (sparse).
truncate -s 64M accent.img
truncate -s 3T huge.img
mapfile -t exfat < <(bash "$root/src/kernel/fs/exfat/host_objects.sh")
mapfile -t mkfs < <(bash "$root/src/kernel/fs/exfat/mkfs/host_objects.sh")
[[ ${#exfat[@]} -gt 0 && ${#mkfs[@]} -eq 1 ]] || { echo "format-exfat: port objects missing" >&2; exit 1; }
nice -n 19 clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -ffunction-sections -fdata-sections -Wl,--gc-sections \
    -DFS_HOST -D_POSIX_C_SOURCE=200809L -pthread \
    -I "$root/src/kernel/include" -I "$root/src/kernel/fs" \
    "$root/src/kernel/fs/fs_port.c" "$root/src/kernel/fs/blkreq.c" "$root/src/kernel/fs/cache.c" \
    "$root/src/kernel/fs/partition.c" "$root/src/kernel/fs/path.c" "$root/src/kernel/fs/fat.c" \
    "$root/src/kernel/fs/vfs.c" "$root/src/kernel/fs/fs_ro.c" "$root/src/kernel/fs/iso9660.c" \
    "$root/src/kernel/fs/ntfs_fs.c" "$root/src/kernel/fs/ntfs_ro.c" "$root/src/kernel/fs/mount.c" \
    "$root/src/kernel/drivers/blkpart.c" "$root/src/kernel/lib/fmt.c" "$root/tests/host/fs/fake.c" \
    "${exfat[@]}" "${mkfs[@]}" "$root/tests/host/fs/test_format_exfat.c" -o "$w/test_format_exfat"
ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 nice -n 19 "$w/test_format_exfat" "$w"
clean_exfat() { # IMAGE LABEL
    local log; log="$(fsck.exfat -n "$1" 2>&1)" || { echo "$log" >&2; echo "FAIL fsck.exfat -n $1" >&2; exit 1; }
    grep -q ': clean' <<<"$log" || { echo "$log" >&2; echo "FAIL fsck.exfat -n $1 not clean" >&2; exit 1; }
    [[ "$(LC_ALL=C.UTF-8 exfatlabel "$1" 2>/dev/null | sed -n 's/^label: //p')" == "$2" ]] || { LC_ALL=C.UTF-8 exfatlabel "$1" >&2; echo "FAIL label of $1" >&2; exit 1; }
    echo "fsck.exfat -n $1: clean, label '$2'"
}
part() { dd if="$1" of="$2" bs=512 skip=2048 status=none; }
clean_exfat blank64.img "Ciuki Stick"
fsck.fat -n fat32.img >/dev/null
[[ "$(mtype -i fat32.img ::FAT32.TXT)" == 'back to FAT32' ]]
mdir -i fat32.img :: | grep -q 'BACKTOFAT'
echo "fsck.fat -n fat32.img: clean, FAT32.TXT and label BACKTOFAT"
part mbr.img mbr.part; clean_exfat mbr.part "PART EX"; rm mbr.part
[[ "$(xxd -s 450 -l 1 -p mbr.img)" == 0c ]] || { echo "FAIL the partition type changed" >&2; exit 1; }
part mbr_linux.img linux.part; clean_exfat linux.part LINUXEX; rm linux.part
clean_exfat big.img STICK64
clean_exfat blank4k.img FOURK
clean_exfat err.img FIRST
fsck.fat -n other.img >/dev/null
clean_exfat accent.img "Ciuki Ñandú"
clean_exfat huge.img "Ciuki 3 TiB"
cd "$root"; rm -rf "$w"
echo "format-exfat host tests: passed"
