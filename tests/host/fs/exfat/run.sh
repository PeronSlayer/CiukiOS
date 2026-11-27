#!/usr/bin/env bash
# fx-usbstick host gate: the Linux v6.12 exFAT port (exfat_ops) against
# exfatprogs-made images (mkfs.exfat, exfatlabel, fsck.exfat -n), ASan+UBSan,
# linked with the production fs_ro.c, cache.c, blkreq.c, fs_port.c, path.c and
# the fake block device. Images are sparse files under build/host/exfat/,
# removed after a passing run. Cases run one at a time at nice 19.
# Usage: run.sh [case...]   (default: probe readonly removal full small medium big views budget bigdir
#        mkfs-compare mkfs-partition mkfs-sector4k mkfs-large mkfs-label mkfs-errors mkfs-mount)
# fx-usbstick round 2: views, budget and bigdir (test_bigdir.c, directories
# of any size) keep their images under build/host/bigdir/, removed on a pass.
# fx-usbstick round 4: mkfs-* (test_mkfs.c) run the exfatprogs 1.4.5
# mkfs.exfat port (src/kernel/fs/exfat/mkfs, combined as the kernel combines
# it) on sparse images under build/host/exfat-mkfs-img/, removed on a pass.
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../../../.." && pwd)"
out="$root/build/host/exfat"
bin="$root/build/host/exfat-test"
bigdir="$root/build/host/bigdir"
mkfsimg="$root/build/host/exfat-mkfs-img"
mkdir -p "$out" "$bin" "$bigdir" "$mkfsimg"
for tool in mkfs.exfat fsck.exfat exfatlabel mkfs.fat mkntfs; do
    command -v "$tool" >/dev/null || { echo "exfat host tests: $tool missing" >&2; exit 1; }
done
mapfile -t port < <(bash "$root/src/kernel/fs/exfat/host_objects.sh")
mapfile -t mkfs < <(bash "$root/src/kernel/fs/exfat/mkfs/host_objects.sh")
nice -n 19 clang -std=c17 -O1 -g -Wall -Wextra -Werror -Wno-unused-parameter -fsanitize=address,undefined \
    -fno-omit-frame-pointer -DFS_HOST -D_POSIX_C_SOURCE=200809L -pthread \
    -I "$root/src/kernel/include" -I "$root/src/kernel/fs" \
    "$root/tests/host/fs/exfat/test_exfat.c" "$root/tests/host/fs/fake.c" \
    "$root/src/kernel/fs/fs_ro.c" "$root/src/kernel/fs/cache.c" "$root/src/kernel/fs/blkreq.c" \
    "$root/src/kernel/fs/fs_port.c" "$root/src/kernel/fs/path.c" "${port[@]}" -o "$bin/test_exfat"
nice -n 19 clang -std=c17 -O1 -g -Wall -Wextra -Werror -Wno-unused-parameter -fsanitize=address,undefined \
    -fno-omit-frame-pointer -DFS_HOST -D_POSIX_C_SOURCE=200809L -pthread \
    -I "$root/src/kernel/include" -I "$root/src/kernel/fs" \
    "$root/tests/host/fs/exfat/test_bigdir.c" "$root/tests/host/fs/fake.c" \
    "$root/src/kernel/fs/fs_ro.c" "$root/src/kernel/fs/cache.c" "$root/src/kernel/fs/blkreq.c" \
    "$root/src/kernel/fs/fs_port.c" "$root/src/kernel/fs/path.c" "${port[@]}" -o "$bin/test_bigdir"
nice -n 19 clang -std=c17 -O1 -g -Wall -Wextra -Werror -Wno-unused-parameter -fsanitize=address,undefined \
    -fno-omit-frame-pointer -DFS_HOST -D_POSIX_C_SOURCE=200809L -pthread \
    -I "$root/src/kernel/include" -I "$root/src/kernel/fs" \
    "$root/tests/host/fs/exfat/test_mkfs.c" "$root/tests/host/fs/fake.c" \
    "$root/src/kernel/fs/fs_ro.c" "$root/src/kernel/fs/cache.c" "$root/src/kernel/fs/blkreq.c" \
    "$root/src/kernel/fs/fs_port.c" "$root/src/kernel/fs/path.c" "${port[@]}" "${mkfs[@]}" -o "$bin/test_mkfs"
cases=("$@")
[[ ${#cases[@]} -gt 0 ]] || cases=(probe readonly removal full small medium big views budget bigdir
    mkfs-compare mkfs-partition mkfs-sector4k mkfs-large mkfs-label mkfs-errors mkfs-mount)
for c in "${cases[@]}"; do
    echo "== exfat $c"
    case "$c" in
    views|budget|bigdir) test="$bin/test_bigdir" dir="$bigdir" ;;
    mkfs-*)
        ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 \
            nice -n 19 "$bin/test_mkfs" "$mkfsimg" "${c#mkfs-}"
        continue ;;
    *) test="$bin/test_exfat" dir="$out" ;;
    esac
    ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 \
        nice -n 19 "$test" "$dir" "$c"
done
rm -rf "$out" "$bigdir" "$mkfsimg"
echo "exfat host tests: all cases passed"
