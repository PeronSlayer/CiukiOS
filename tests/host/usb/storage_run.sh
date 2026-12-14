#!/usr/bin/env bash
set -euo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)"
out="$root/build/host/usb"
mkdir -p "$out"
export TMPDIR="$out" PYTHONDONTWRITEBYTECODE=1 ASAN_OPTIONS=detect_leaks=0
python3 "$root/tests/host/fs/fixtures.py"
build_test() {
local name=$1; shift
clang -std=c17 -O1 -g -Wall -Wextra -Werror -DCIUKI_USB_HOST -DFS_HOST -D_POSIX_C_SOURCE=200809L -pthread "$@" \
    -ffunction-sections -fdata-sections -Wl,--gc-sections \
    -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -I "$root/src/kernel/include" "$root/tests/host/usb/$name.c" \
    "$root/src/kernel/usb/usb_core.c" "$root/src/kernel/usb/ehci.c" "$root/src/kernel/usb/usb_storage.c" \
    "$root/src/kernel/usb/uhci.c" "$root/src/kernel/usb/usb_interrupt.c" "$root/src/kernel/lib/fmt.c" \
    "$root/src/kernel/core/bootlog.c" "$root/src/kernel/fs/fs_port.c" "$root/src/kernel/fs/blkreq.c" "$root/src/kernel/fs/cache.c" \
    "$root/src/kernel/fs/partition.c" "$root/src/kernel/fs/path.c" \
    "$root/src/kernel/fs/fat.c" "$root/src/kernel/fs/vfs.c" \
    "$root/src/kernel/fs/fs_ro.c" "$root/src/kernel/fs/iso9660.c" \
    "$root/src/kernel/drivers/blkpart.c" "$root/src/kernel/fs/mount.c" \
    "$root/tests/host/usb/media_changed_stub.c" \
    -Wl,--wrap=storage_removable_media_changed,--wrap=storage_add_removable_bounded \
    -I "$out" -o "$out/$name"
}
build_test removal_recovery_test -Wl,--wrap=cache_fault_mark,--wrap=cache_media_lost,--wrap=fs_page_free
"$out/removal_recovery_test" "$root/build/host/fs/fat12.img" "$root/build/host/fs/fat16.img" "$root/build/host/fs/fat32.img"
if [[ ${1:-} == --removal-recovery-only ]]; then exit 0; fi
build_test storage_test
"$out/storage_test" "$root/build/host/fs/fat12.img" "$root/build/host/fs/fat16.img" "$root/build/host/fs/fat32.img"
build_test f1_74_test
"$out/f1_74_test" "$root/build/host/fs/fat16.img"
build_test f1_81_test
"$out/f1_81_test" "$root/build/host/fs/fat16.img"
# f1-96: negotiated 64 KiB READ(10)/WRITE(10), TD ring, fallback, 5 MB copy.
build_test f1_96_test
"$out/f1_96_test" "$root/build/host/fs/fat16.img"

# Replay the real run queue policy while the USB bind worker sleeps.
python3 - "$root" "$out" <<'PYTHON'
from pathlib import Path
import re, sys
root, out = map(Path, sys.argv[1:])
s = (root / "src/kernel/core/task.c").read_text()
body = s[s.index("static struct task *rq_head"):s.index("static struct task *all_tasks")].replace("static ","static __attribute__((unused)) ")
# fx-fgproc/fx-t23desk: include the production predicates used by the queue.
for name in ("rq_remove", "task_foreground", "priority_base", "priority_init", "rq_link", "starvation_eligible", "rq_push", "tick_reached", "device_throttled", "device_urgent", "rq_take", "fg_protecting", "fg_waiting", "rq_pick", "rq_pop"):
    match = re.search(r"^static [^\n]+\b"+name+r"\([^\n]*\)\n\{",s,re.M)
    assert match, name
    depth, end = 1, match.end()
    while depth:
        depth += (s[end]=="{")-(s[end]=="}"); end += 1
    body += s[match.start():end]+"\n"
(out / "usb_bind_queues.inc").write_text(body)
PYTHON
build_test bind_freeze_test
"$out/bind_freeze_test" "$root/build/host/fs/fat12.img" "$root/build/host/fs/fat16.img" "$root/build/host/fs/fat32.img"
# f1-96b: drained TD ring, early-Intel element erratum, same-chain retry, 128/8/1 ladder.
build_test f1_96b_test
"$out/f1_96b_test" "$root/build/host/fs/fat16.img"
# fx-21: a stick enumerated through the full UHCI schedule (PORTSC reset and
# PE, address 0, SET_ADDRESS, descriptors, BOT bind, E: mount, fx-17 loop).
build_test fx21_test
"$out/fx21_test" "$root/build/host/fs/fat16.img"
# fx-usbstick: Linux v6.12 usb-storage quirks (unmodified unusual_devs.h)
# and the usb-storage/sd bind, transport and capacity paths.
(cd "$root/third_party/linux-usb-storage" && sha256sum --quiet -c SHA256SUMS)
entries=$(python3 -I - "$root/third_party/linux-usb-storage/drivers/usb/storage/unusual_devs.h" <<'PYTHON'
import re, sys
text = re.sub(r"/\*.*?\*/", "", open(sys.argv[1]).read(), flags=re.S)
print(len(re.findall(r"\b(?:UNUSUAL_DEV|COMPLIANT_DEV|USUAL_DEV)\s*\(", text)))
PYTHON
)
build_test storage_linux_test "-DUNUSUAL_DEVS_ENTRIES=$entries"
"$out/storage_linux_test" "$root/build/host/fs/fat16.img"
# fx-usbstick round 2: end to end through the real storage layer (mount.c,
# partition.c, fat.c, fs_ro.c, NTFS and the exFAT port), no --wrap: a card
# reader (empty, FAT16 card, exFAT card swapped in, card out, Safely Remove)
# and a 4 KiB-logical-block disk (GPT by sfdisk --sector-size 4096, exFAT by
# mkfs.exfat -s 4096), checked afterwards by fsck.exfat -n. Images are made
# by the real tools under build/host/usb-e2e/ and removed after a pass.
e2e="$root/build/host/usb-e2e"
for tool in mkfs.fat mcopy mkfs.exfat fsck.exfat sfdisk mkntfs; do
    command -v "$tool" >/dev/null || { echo "usb e2e: $tool missing" >&2; exit 1; }
done
rm -rf "$e2e"; mkdir -p "$e2e"
printf 'hello from the card\n' >"$e2e/hello.txt"
truncate -s 32M "$e2e/card16.img"; mkfs.fat -F 16 -n CARD16 "$e2e/card16.img" >/dev/null
mcopy -i "$e2e/card16.img" "$e2e/hello.txt" ::HELLO.TXT
truncate -s 64M "$e2e/cardex.img"; mkfs.exfat -q -L CARDEX "$e2e/cardex.img" >/dev/null
# fx-usbstick round 3: an NTFS medium the size of the exFAT card.
truncate -s 64M "$e2e/ntfs.img"; mkntfs -q -F -Q -L NTFSK "$e2e/ntfs.img" >/dev/null
truncate -s 64M "$e2e/exfat4k.part"; mkfs.exfat -q -s 4096 -L EX4K "$e2e/exfat4k.part" >/dev/null
truncate -s $((20000 * 4096)) "$e2e/disk4k.img"
sfdisk --sector-size 4096 -q "$e2e/disk4k.img" >/dev/null <<'T'
label: gpt
start=256, size=16384, type=EBD0A0A2-B9E5-4433-87C0-68B6B72699C7
T
dd if="$e2e/exfat4k.part" of="$e2e/disk4k.img" bs=4096 seek=256 conv=notrunc,sparse status=none
mapfile -t exfat_objects < <(bash "$root/src/kernel/fs/exfat/host_objects.sh")
clang -std=c17 -O1 -g -Wall -Wextra -Werror -DCIUKI_USB_HOST -DFS_HOST -D_POSIX_C_SOURCE=200809L -pthread -DFX_EXFAT \
    -ffunction-sections -fdata-sections -Wl,--gc-sections \
    -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -I "$root/src/kernel/include" "$root/tests/host/usb/usb_e2e_test.c" \
    "$root/src/kernel/usb/usb_core.c" "$root/src/kernel/usb/ehci.c" "$root/src/kernel/usb/usb_storage.c" \
    "$root/src/kernel/usb/uhci.c" "$root/src/kernel/usb/usb_interrupt.c" "$root/src/kernel/lib/fmt.c" \
    "$root/src/kernel/core/bootlog.c" "$root/src/kernel/fs/fs_port.c" "$root/src/kernel/fs/blkreq.c" "$root/src/kernel/fs/cache.c" \
    "$root/src/kernel/fs/partition.c" "$root/src/kernel/fs/path.c" \
    "$root/src/kernel/fs/fat.c" "$root/src/kernel/fs/vfs.c" \
    "$root/src/kernel/fs/fs_ro.c" "$root/src/kernel/fs/iso9660.c" \
    "$root/src/kernel/fs/ntfs_fs.c" "$root/src/kernel/fs/ntfs_ro.c" \
    "$root/src/kernel/drivers/blkpart.c" "$root/src/kernel/fs/mount.c" "${exfat_objects[@]}" \
    -I "$out" -o "$out/usb_e2e_test"
"$out/usb_e2e_test" "$e2e"
dd if="$e2e/disk4k.img" of="$e2e/written.part" bs=4096 skip=256 count=16384 status=none
fsck.exfat -n "$e2e/written.part"
rm -rf "$e2e"
echo "usb e2e: fsck.exfat -n clean"
